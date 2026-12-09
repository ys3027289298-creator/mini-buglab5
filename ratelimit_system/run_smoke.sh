#!/usr/bin/env bash
# ratelimit_system 端到端冒烟：启动服务端 -> 200 突发 + 200 摊开 ->
# 校验入口判定 / 额度接口 / SQLite 限流表 / 批汇总 / 前端页面 -> 关闭服务。
# 只用 Python 标准库 + sqlite3，无需安装依赖。
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$HERE"

export RL_PORT="${RL_PORT:-18091}"
export RL_DB="${RL_DB:-$HERE/data/ratelimit.db}"
export RL_BASE="http://127.0.0.1:${RL_PORT}"

# 回环直连：环境自带的 no_proxy 用 127.* 通配，Python urllib 不匹配该写法，
# 会把本机压测流量送到 7897 代理；这里补上精确主机名。
export NO_PROXY="127.0.0.1,localhost,${NO_PROXY:-}"
export no_proxy="$NO_PROXY"

mkdir -p "$HERE/data"
rm -f "$RL_DB" "$RL_DB-wal" "$RL_DB-shm"

SERVER_PID=""
cleanup() {
  if [[ -n "$SERVER_PID" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
  fi
}
trap cleanup EXIT

echo "== [1/4] 启动限流服务端 port=$RL_PORT db=$RL_DB =="
python3 server.py > "$HERE/data/server.log" 2>&1 &
SERVER_PID=$!

# 等待健康检查（smoke.py 内部也会等）
for i in $(seq 1 100); do
  if python3 - "$RL_BASE/api/health" <<'PY' 2>/dev/null
import sys, urllib.request
try:
    with urllib.request.urlopen(sys.argv[1], timeout=2) as r:
        sys.exit(0 if r.status == 200 else 1)
except Exception:
    sys.exit(1)
PY
  then break; fi
  if ! kill -0 "$SERVER_PID" 2>/dev/null; then
    echo "server exited early; data/server.log:" >&2
    cat "$HERE/data/server.log" >&2 || true
    exit 1
  fi
  sleep 0.2
done

echo "== [2/4] 端到端流量与落库/额度/前端校验 =="
python3 smoke.py

echo "== [3/4] 调度任务按批汇总（CLI 幂等再跑一批） =="
python3 aggregate.py --db "$RL_DB" --window-ms 1000 --once

echo "== [4/4] 汇总表内容核对 =="
python3 - "$RL_DB" <<'PY'
import sqlite3, sys
con = sqlite3.connect(sys.argv[1])
rows = con.execute(
    "SELECT caller_id, SUM(admitted), SUM(rejected), COUNT(*) "
    "FROM rate_limit_summary GROUP BY caller_id ORDER BY caller_id").fetchall()
for caller, a, r, w in rows:
    print(f"summary {caller}: admitted={a} rejected={r} windows={w}")
    assert a + r == 200, (caller, a, r)
assert len(rows) == 2, rows
print("SUMMARY TABLE OK")
PY

echo "SYSTEM SMOKE ALL PASS"
