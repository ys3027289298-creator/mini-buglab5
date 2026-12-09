"""调度任务：把 rate_limit_events 流水按批汇总到 rate_limit_summary。

用法：
  python3 aggregate.py --once                 # 跑一批（全量幂等汇总）后退出
  python3 aggregate.py --loop --interval 2    # 常驻调度，每 2 秒一批
  python3 aggregate.py --db /path/db.sqlite --window-ms 1000
"""

from __future__ import annotations

import argparse
import time

from store import RateLimitStore


def main() -> int:
    ap = argparse.ArgumentParser(description="按批汇总限流消耗记录")
    ap.add_argument("--db", default=None, help="SQLite 路径（默认取 RL_DB 或 data/ratelimit.db）")
    ap.add_argument("--window-ms", type=int, default=1000, help="汇总窗口毫秒，默认 1000")
    ap.add_argument("--once", action="store_true", help="执行一批后退出")
    ap.add_argument("--loop", action="store_true", help="按 --interval 周期调度")
    ap.add_argument("--interval", type=float, default=2.0, help="循环调度间隔秒")
    args = ap.parse_args()

    import os
    from pathlib import Path
    db = args.db or os.environ.get("RL_DB", str(Path(__file__).resolve().parent / "data" / "ratelimit.db"))
    window_ns = max(1, args.window_ms) * 1_000_000

    store = RateLimitStore(db)
    try:
        if args.loop:
            while True:
                n = store.aggregate_once(window_ns)
                counts = store.event_counts()
                print(f"[aggregate] batch ok summary_rows={n} events={counts['events']} "
                      f"admitted={counts['admitted']} rejected={counts['rejected']}", flush=True)
                time.sleep(max(0.1, args.interval))
        else:
            n = store.aggregate_once(window_ns)
            counts = store.event_counts()
            print(f"[aggregate] once ok summary_rows={n} events={counts['events']} "
                  f"admitted={counts['admitted']} rejected={counts['rejected']}", flush=True)
    finally:
        store.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
