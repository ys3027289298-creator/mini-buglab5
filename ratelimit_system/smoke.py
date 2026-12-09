"""端到端冒烟：打流量 -> 校验入口判定 / 额度接口 / SQLite 流水 / 批汇总 / 前端页面。

集成层不使用虚拟时钟，因此断言按真实语义设计：
- 突发调用方使用慢补充档（quantum=30s）：即使 200 并发在高负载下被调度
  拉长到数秒，突发窗口内也不会跨过补充量子，入口必须恰好放行 cap=4（C4）。
- 摊开调用方使用 10 tokens/s 档；逐条收集服务端响应里的 ts_ns，用与服务端
  同一个 rlcore.TokenBucket 按相同时间戳序列回放，决策必须逐条一致
  （入口路径线性记账的端到端预言机，免疫墙钟拉伸）。
- 另外在进程内用同一核心按题述虚拟时间轴复现“全打一点=4 / 摊一秒=10”。

由 run_smoke.sh 在 server.py 启动后调用；只用标准库 + 同包模块。
"""

from __future__ import annotations

import json
import os
import sys
import threading
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from rlcore import TokenBucket
from store import RateLimitStore

# 本机回环一律直连：环境里的 http_proxy/no_proxy（如 127.* 写法）
# 不能被 urllib 正确匹配，200 并发突发会被代理拉长甚至返回错误页。
urllib.request.install_opener(
    urllib.request.build_opener(urllib.request.ProxyHandler({}))
)

BASE = os.environ.get("RL_BASE", "http://127.0.0.1:18091")
DB = os.environ.get("RL_DB", str(Path(__file__).resolve().parent / "data" / "ratelimit.db"))
N = 200
# 突发档用超大量子（约 31.7 年）：本机 monotonic 运行时长远小于它，首次补充
# add=now//Q=0 且不推进时间戳，于是无论 200 并发在高负载下把入口时间戳
# 拉多长，突发窗口内都不可能跨过补充边界——该场景确定性地只消耗初始满桶
# cap=4，用于在真实 HTTP 并发栈上验证 C4（同刻 200 连打 <= 容量）。
# 题述 4 vs 10 的线性补充语义由 story_replay_in_core() 的虚拟时间轴精确复现，
# 摊开场景由时间戳回放预言机校验，均不依赖真实墙钟相位。
BURST_CAP, BURST_QNS = 4, 10**18
SPREAD_CAP, SPREAD_QNS = 4, 100_000_000            # 10 tokens/s

failures: list[str] = []


def check(cond: bool, msg: str) -> None:
    print(f"  [{'PASS' if cond else 'FAIL'}] {msg}", flush=True)
    if not cond:
        failures.append(msg)


def http(method: str, path: str, body: dict | None = None, timeout: float = 15.0):
    data = None if body is None else json.dumps(body).encode("utf-8")
    req = urllib.request.Request(BASE + path, data=data, method=method,
                                 headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.status, json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", "replace")
        try:
            return e.code, json.loads(raw)
        except json.JSONDecodeError:
            return e.code, {"ok": False, "error": f"non-json HTTP {e.code}: {raw[:160]}"}
    except Exception as e:  # 连接重置/拒绝等：合成错误，由调用方计数
        return 0, {"ok": False, "error": f"transport: {type(e).__name__}: {e}"}


def wait_health(deadline_s: float = 30.0) -> None:
    t0 = time.time()
    while time.time() - t0 < deadline_s:
        try:
            st, body = http("GET", "/api/health", timeout=2)
            if st == 200 and body.get("ok"):
                print(f"server healthy after {time.time() - t0:.2f}s: {body}", flush=True)
                return
        except Exception:
            pass
        time.sleep(0.2)
    raise RuntimeError("server did not become healthy")


def set_policy(caller: str, cap: int, qns: int) -> None:
    st, body = http("POST", "/api/admin/policy",
                    {"caller": caller, "interface": "orders", "cap": cap, "quantum_ns": qns})
    check(st == 200 and body.get("ok"), f"set policy {caller}/orders cap={cap} qns={qns}")


def fire_burst(caller: str) -> tuple[int, list[str]]:
    barrier = threading.Barrier(N)
    errors: list[str] = []
    err_lock = threading.Lock()

    def one(_i: int) -> int:
        barrier.wait()
        st, body = http("POST", "/api/v1/invoke", {"caller": caller, "interface": "orders"})
        if st == 0 or (st != 200 and st != 429):
            with err_lock:
                errors.append(str(body.get("error"))[:120])
        return 1 if st == 200 and body.get("allowed") else 0

    with ThreadPoolExecutor(max_workers=N) as pool:
        results = list(pool.map(one, range(N)))
    return sum(results), errors


def fire_spread(caller: str, pace_s: float = 0.0) -> list[dict]:
    """顺序发 200 个请求，收集每个响应（含服务端 ts_ns / allowed）。"""
    bodies: list[dict] = []
    for _i in range(N):
        _st, body = http("POST", "/api/v1/invoke", {"caller": caller, "interface": "orders"})
        bodies.append(body)
        if pace_s:
            time.sleep(pace_s)
    return bodies


def story_replay_in_core() -> None:
    """用服务端同一个 rlcore 核心复现题述 4 vs 10（虚拟毫秒时间轴）。"""
    q_ns = 166_666_666
    w_ns = 1_000_000_000
    point = TokenBucket(cap=4, quantum_ns=q_ns)
    point_ok = sum(point.take(100 * 1_000_000) for _ in range(N))  # 同一时刻
    spread = TokenBucket(cap=4, quantum_ns=q_ns)
    spread_ok = 0
    for i in range(N):
        t = (i * w_ns) // (N - 1)
        spread_ok += int(spread.take(t))
    print(f"  核心题述复现: 全打一点={point_ok}（应 4），摊到一秒={spread_ok}（应 10），"
          f"比值={spread_ok / point_ok:.2f}", flush=True)
    check(point_ok == 4, "题述/核心: 200 全打一个时刻通过 4")
    check(spread_ok == 10, "题述/核心: 同档 200 摊到一秒通过 10")


def main() -> int:
    print(f"== smoke against {BASE} db={DB} ==", flush=True)
    wait_health()
    story_replay_in_core()

    # 前端页面
    try:
        with urllib.request.urlopen(BASE + "/", timeout=5) as resp:
            html = resp.read().decode("utf-8")
            page_ok = resp.status == 200 and "限流额度面板" in html
    except Exception as e:  # noqa: BLE001
        page_ok = False
        html = ""
        print(f"  frontend fetch error: {e}", flush=True)
    check(page_ok, "GET / 返回前端额度面板 HTML")

    burst_caller, spread_caller = "smoke-burst", "smoke-spread"
    set_policy(burst_caller, BURST_CAP, BURST_QNS)
    set_policy(spread_caller, SPREAD_CAP, SPREAD_QNS)

    print("-- 场景 A：200 请求同一时刻并发打在入口（慢补充档） --", flush=True)
    burst_ok, errors = fire_burst(burst_caller)
    if errors:
        print(f"   burst HTTP/transport errors={len(errors)} first={errors[0]}", flush=True)
    print(f"   burst admitted={burst_ok} (cap={BURST_CAP})", flush=True)
    check(not errors, f"200 并发全部得到 HTTP 判定（传输错误 {len(errors)} 个）")
    check(burst_ok <= BURST_CAP, "C4/系统: 同一时刻 200 并发通过数不超过容量 4")
    check(burst_ok == BURST_CAP, "C4/系统: 慢补充档下并发突发恰好放行 4 个")

    st, q = http("GET", f"/api/quota?caller={burst_caller}&interface=orders")
    check(st == 200 and q.get("cap") == BURST_CAP and q.get("remaining") == 0,
          f"前端额度接口显示突发方剩余 0（got remaining={q.get('remaining')}）")

    print("-- 场景 B：200 请求顺序进入入口（10 tokens/s 档），时间戳回放预言机 --", flush=True)
    bodies = fire_spread(spread_caller)
    spread_ok = sum(1 for b in bodies if b.get("allowed"))
    print(f"   spread admitted={spread_ok}", flush=True)
    check(all("ts_ns" in b and "allowed" in b for b in bodies), "每个响应携带服务端时间戳与判定")

    # 用同一核心按响应时间戳回放，逐条比对服务端判定
    oracle = TokenBucket(cap=SPREAD_CAP, quantum_ns=SPREAD_QNS)
    mismatches = 0
    oracle_ok = 0
    for b in bodies:
        decided = bool(b.get("allowed"))
        replayed = oracle.take(int(b["ts_ns"]))
        oracle_ok += int(replayed)
        if replayed != decided:
            mismatches += 1
    print(f"   oracle replay: server={spread_ok} core-replay={oracle_ok} mismatches={mismatches}",
          flush=True)
    check(mismatches == 0, "入口判定与 rlcore 线性桶按相同时间戳逐条一致")
    check(spread_ok == oracle_ok, "端到端通过量与核心回放一致")
    check(spread_ok > BURST_CAP, "摊开（有时间补充）比突发容量通过更多，线性补充在真实链路生效")

    st, ov = http("GET", "/api/overview")
    check(st == 200 and any(k["caller"] == spread_caller for k in ov.get("keys", [])),
          "/api/overview 按接口列出每个调用方额度")

    # 数据库限流表：流水逐条落库，allowed 汇总与入口判定一致
    store = RateLimitStore(DB)
    try:
        for caller, http_ok in ((burst_caller, burst_ok), (spread_caller, spread_ok)):
            counts = store.event_counts(caller, "orders")
            check(counts["events"] == N, f"限流表 {caller} 落了 {N} 条消耗记录（got {counts['events']}）")
            check(counts["admitted"] == http_ok,
                  f"限流表 {caller} 通过汇总 {counts['admitted']} == 入口判定 {http_ok}")
            check(counts["rejected"] == N - http_ok, f"限流表 {caller} 拒绝数正确")

        rows = store.aggregate_once(1_000_000_000)
        print(f"   aggregate summary rows={rows}", flush=True)
        for caller in (burst_caller, spread_caller):
            totals = store.summary_totals(caller, "orders")
            check(totals["admitted"] + totals["rejected"] == N,
                  f"批汇总 {caller} 通过+拒绝 == {N}（windows={totals['windows']}）")
    finally:
        store.close()

    if failures:
        print(f"SMOKE FAIL: {len(failures)} check(s) failed", flush=True)
        for f in failures:
            print("  - " + f, flush=True)
        return 1
    print("SYSTEM SMOKE ALL PASS", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
