#!/usr/bin/env bash
#
# run_acceptance.sh —— 心跳失联误判修复的八道门验收，产出相互独立的实测记录：
#   record_1_gate_asan.txt  八道门全量套件（-O1 -g + ASan+UBSan）
#   record_2_perf_o2.txt    门5 计时（-O2，hb_alive/hb_check 批量 + 逐次分位，预算 10us）
#   record_3_gate_o2.txt    八道门全量套件（-O2）
#   record_4_make_modes.txt 仓库 Makefile 自带 asan(-O0+san) / plain(-O0) 两种模式
# 任一门判负只看自己那份记录，不互相补偿；脚本最终以总判定退出。
#
# 八条目标（全部同时成立才算过）：
#   1) 心跳按时到达的节点不能被判失联（周期流/抖动流/边界）；
#   2) 真正失联的节点在 3 倍间隔内被发现（I=1..60s 逐档精确边界）；
#   3) 误判率 <= 万分之一（数百万次判定 + 24h 大规模分母）；
#   4) 间隔 1s..60s 每一档都满足前两条；
#   5) 一次判定 <= 10us（实测纳秒级，三个数量级余量）；
#   6) 虚拟连续跑一天误判次数为 0（含 N=1024,I=10s 整日 8847 万次扫描）；
#   7) 节点数 N=3..1024 每一档都满足前六条（1022 档逐档集群仿真）；
#   8) 阈值 T 与间隔 I 任意配置（720 笛卡尔 + 2000 随机对）都满足前三条。
# 另含周一事故复现：同一选主路径/心跳表压测流下旧零容差判据 vs 新判据对照。
#
# 用法: bash acceptance/run_acceptance.sh
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/artifacts/acceptance"
BUILD="$ROOT/build/accept"
CC="${CC:-gcc}"
SAN_PAT='ERROR: AddressSanitizer|runtime error:|UndefinedBehaviorSanitizer|ThreadSanitizer|LeakSanitizer|heap-buffer-overflow|stack-buffer-overflow|use-after-free'

mkdir -p "$OUT" "$BUILD"

env_header() {
    echo "# generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# host: $(uname -srm)"
    echo "# compiler: $($CC --version | head -1)"
    echo "# cpu: $(grep -m1 'Model name' /proc/cpuinfo | cut -d: -f2 | sed 's/^ //')"
    echo "# nproc: $(nproc)"
    echo "# loadavg: $(cat /proc/loadavg)"
    echo
}

# 跑一个验收二进制并生成记录：$1=记录名 $2=二进制 $3=参数 $4=门标题
run_gate_record() {
    local rec="$1" bin="$2" args="$3" title="$4"
    local raw="$OUT/.${rec}.raw" tmp="$OUT/${rec}.tmp" rc=0
    env_header > "$tmp"
    echo "## $title" >> "$tmp"
    echo "# command: $bin $args" >> "$tmp"
    echo >> "$tmp"
    # shellcheck disable=SC2086
    "$bin" $args > "$raw" 2>&1
    rc=$?
    cat "$raw" >> "$tmp"
    echo >> "$tmp"
    echo "exit_code=$rc" >> "$tmp"
    local verdict="FAIL"
    if [ "$rc" -eq 0 ] && grep -q 'verdict=PASS' "$raw" && ! grep -qE "$SAN_PAT" "$raw"; then
        verdict="PASS"
    fi
    echo "VERDICT: $verdict" >> "$tmp"
    mv "$tmp" "$OUT/$rec"
    rm -f "$raw"
    cat "$OUT/$rec"
    return 0
}

echo "== 构建验收二进制 =="
set -e
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -O2 \
    -I"$ROOT/include" \
    "$ROOT/tests/test_heartbeat.c" "$ROOT/src/heartbeat.c" \
    -o "$BUILD/heartbeat_gate_o2"
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$ROOT/include" \
    "$ROOT/tests/test_heartbeat.c" "$ROOT/src/heartbeat.c" \
    -o "$BUILD/heartbeat_gate_asan"
set +e
echo "build ok"

# ---------- 记录 1：ASan+UBSan 全量八道门 ----------
run_gate_record record_1_gate_asan.txt \
    "$BUILD/heartbeat_gate_asan" "all" \
    "门1-8 全量套件（ASan+UBSan，-O1）"

# ---------- 记录 2：-O2 计时门（门5） ----------
run_gate_record record_2_perf_o2.txt \
    "$BUILD/heartbeat_gate_o2" "perf" \
    "门5 单次判定 <= 10us（-O2，批量最优/中位 + 20 万次逐次分位）"

# ---------- 记录 3：-O2 全量八道门 ----------
run_gate_record record_3_gate_o2.txt \
    "$BUILD/heartbeat_gate_o2" "all" \
    "门1-8 全量套件（-O2）"

# ---------- 记录 4：仓库 Makefile 自带两种模式 ----------
REC="$OUT/record_4_make_modes.txt"
RAW="$OUT/.record_4_make_modes.raw"
TMP="$OUT/record_4_make_modes.tmp"
env_header > "$TMP"
echo "## 仓库 Makefile 回归：MODE=asan（默认，-g + ASan/UBSan）与 MODE=plain（-O0 -g）" >> "$TMP"
echo "# command: make -C $ROOT MODE=asan build/asan/test_heartbeat && ./build/asan/test_heartbeat ; make MODE=plain build/plain/test_heartbeat && ./build/plain/test_heartbeat" >> "$TMP"
echo >> "$TMP"
{
    echo "### make MODE=asan"
    make -C "$ROOT" CC="$CC" MODE=asan build/asan/test_heartbeat
    echo "--- run build/asan/test_heartbeat ---"
    "$ROOT/build/asan/test_heartbeat"
    echo "asan_run_exit=$?"
    echo
    echo "### make MODE=plain"
    make -C "$ROOT" CC="$CC" MODE=plain build/plain/test_heartbeat
    echo "--- run build/plain/test_heartbeat ---"
    "$ROOT/build/plain/test_heartbeat"
    echo "plain_run_exit=$?"
} > "$RAW" 2>&1
cat "$RAW" >> "$TMP"
echo >> "$TMP"
make_verdict="FAIL"
if grep -q 'asan_run_exit=0' "$RAW" \
   && grep -q 'plain_run_exit=0' "$RAW" \
   && [ "$(grep -c 'verdict=PASS' "$RAW")" -eq 2 ] \
   && ! grep -qE "$SAN_PAT" "$RAW"; then
    make_verdict="PASS"
fi
echo "VERDICT: $make_verdict" >> "$TMP"
mv "$TMP" "$REC"
rm -f "$RAW"
cat "$REC"

# ---------- 总判定：四份记录全部 PASS ----------
echo
echo "== 验收记录汇总 =="
overall="PASS"
for rec in "$OUT"/record_*.txt; do
    v="$(grep '^VERDICT:' "$rec" | tail -1 | awk '{print $2}')"
    echo "  $(basename "$rec"): ${v:-MISSING}"
    [ "$v" = "PASS" ] || overall="FAIL"
done
if [ "$overall" = "PASS" ]; then
    echo "ACCEPTANCE: PASS —— 心跳八条目标同时成立"
else
    echo "ACCEPTANCE: FAIL —— 存在未通过的门，见 $OUT"
    exit 1
fi
