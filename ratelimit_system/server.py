"""限流服务端入口路径（标准库实现，无第三方依赖）。

链路：HTTP 请求进入入口 -> 按 (caller, interface) 取令牌桶做线性补充+扣减
-> 判定结果同步写入 SQLite rate_limit_events 限流表 -> 返回放行/429 与剩余额度。
前端面板通过 /api/overview 按接口展示每个调用方还剩多少额度；
aggregate.py 作为调度任务按批把流水汇总进 rate_limit_summary。

环境变量：
  RL_PORT  监听端口（默认 18091）
  RL_DB    SQLite 路径（默认 ratelimit_system/data/ratelimit.db）
  RL_CAP / RL_QNS  未显式配置策略时的默认容量 / 每令牌补充纳秒数
"""

from __future__ import annotations

import json
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse, parse_qs

from rlcore import BucketRegistry
from store import RateLimitStore

HERE = Path(__file__).resolve().parent
STATIC_DIR = HERE / "static"
DEFAULT_DB = HERE / "data" / "ratelimit.db"

PORT = int(os.environ.get("RL_PORT", "18091"))
DB_PATH = os.environ.get("RL_DB", str(DEFAULT_DB))
DEFAULT_CAP = int(os.environ.get("RL_CAP", "10"))
DEFAULT_QNS = int(os.environ.get("RL_QNS", "100_000_000"))  # 10 tokens/s

store = RateLimitStore(DB_PATH)
registry = BucketRegistry()
_started_at = time.monotonic_ns()

# 策略档缓存在入口内存中：限流判定是热路径，不能每个请求都查 SQLite；
# 策略的持久化在 rate_limit_policy 表，管理接口变更时同步刷新缓存。
POLICY_CACHE: dict[tuple[str, str], tuple[int, int]] = {}
POLICY_LOCK = threading.Lock()


def policy_for(caller: str, interface: str) -> tuple[int, int]:
    """读取档位：内存缓存 -> 策略表 -> 默认档（并落库）。"""
    key = (caller, interface)
    with POLICY_LOCK:
        cached = POLICY_CACHE.get(key)
    if cached is not None:
        return cached
    row = store.get_policy(caller, interface)
    if row is not None:
        cap, qns = int(row["cap"]), int(row["quantum_ns"])
    else:
        cap, qns = DEFAULT_CAP, DEFAULT_QNS
        store.upsert_policy(caller, interface, cap, qns)
    with POLICY_LOCK:
        POLICY_CACHE[key] = (cap, qns)
    return cap, qns


def remember_policy(caller: str, interface: str, cap: int, qns: int) -> None:
    with POLICY_LOCK:
        POLICY_CACHE[(caller, interface)] = (cap, qns)


def handle_invoke(caller: str, interface: str) -> tuple[int, dict]:
    """入口路径核心：原子判定 + 同步落库。返回 (http_status, body)。"""
    if not caller or not interface:
        return 400, {"ok": False, "error": "caller and interface are required"}
    cap, qns = policy_for(caller, interface)
    bucket = registry.get_or_create(caller, interface, cap, qns)
    now_ns = time.monotonic_ns()
    lock = registry.lock_for(caller, interface)
    with lock:
        allowed = bucket.take(now_ns)
        remaining = bucket.tokens
    # 令牌消耗记录落数据库的限流表（判定与落库分离，锁不跨 DB 提交）。
    event_id = store.record_event(
        now_ns, caller, interface, allowed, remaining, cap, qns
    )
    body = {
        "ok": True,
        "allowed": allowed,
        "caller": caller,
        "interface": interface,
        "remaining": remaining,
        "cap": cap,
        "refill_per_sec": round(1_000_000_000.0 / qns, 3),
        "event_id": event_id,
        "ts_ns": now_ns,
    }
    return (200 if allowed else 429), body


class Handler(BaseHTTPRequestHandler):
    server_version = "RLSystem/1.0"

    def log_message(self, fmt: str, *args) -> None:  # 安静一点，日志写文件由脚本重定向
        return

    def _send_json(self, status: int, obj: dict | list) -> None:
        data = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _send_file(self, path: Path, ctype: str) -> None:
        try:
            data = path.read_bytes()
        except OSError:
            self._send_json(404, {"ok": False, "error": "not found"})
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self) -> None:  # noqa: N802
        parsed = urlparse(self.path)
        path = parsed.path
        if path in ("/", "/index.html"):
            self._send_file(STATIC_DIR / "index.html", "text/html; charset=utf-8")
            return
        if path == "/api/health":
            self._send_json(200, {"ok": True, "service": "ratelimit-system",
                                  "uptime_s": round((time.monotonic_ns() - _started_at) / 1e9, 3)})
            return
        if path == "/api/quota":
            q = parse_qs(parsed.query)
            caller = (q.get("caller", [""])[0]).strip()
            interface = (q.get("interface", [""])[0]).strip()
            if not caller or not interface:
                self._send_json(400, {"ok": False, "error": "caller & interface required"})
                return
            cap, qns = policy_for(caller, interface)
            bucket = registry.get_or_create(caller, interface, cap, qns)
            with registry.lock_for(caller, interface):
                remaining = bucket.tokens
            self._send_json(200, {"ok": True, "caller": caller, "interface": interface,
                                  "cap": cap, "remaining": remaining,
                                  "quantum_ns": qns,
                                  "refill_per_sec": round(1e9 / qns, 3),
                                  "summary": store.latest_summary(caller, interface)})
            return
        if path == "/api/overview":
            keys = registry.snapshot()
            for k in keys:
                k["summary"] = store.latest_summary(k["caller"], k["interface"])
                k["counts"] = store.event_counts(k["caller"], k["interface"])
            self._send_json(200, {"ok": True, "keys": keys,
                                  "policies": store.list_policies()})
            return
        self._send_json(404, {"ok": False, "error": "unknown path"})

    def do_POST(self) -> None:  # noqa: N802
        parsed = urlparse(self.path)
        length = int(self.headers.get("Content-Length", "0") or "0")
        raw = self.rfile.read(length) if length > 0 else b"{}"
        try:
            payload = json.loads(raw.decode("utf-8") or "{}")
            if not isinstance(payload, dict):
                raise ValueError("body must be a JSON object")
        except (UnicodeDecodeError, json.JSONDecodeError, ValueError):
            self._send_json(400, {"ok": False, "error": "invalid JSON body"})
            return

        if parsed.path == "/api/admin/policy":
            try:
                caller = str(payload["caller"]).strip()
                interface = str(payload["interface"]).strip()
                cap = int(payload["cap"])
                qns = int(payload.get("quantum_ns", DEFAULT_QNS))
                if not caller or not interface or cap < 0 or qns <= 0:
                    raise ValueError("bad policy")
            except (KeyError, TypeError, ValueError):
                self._send_json(400, {"ok": False, "error": "need caller, interface, cap>="})
                return
            store.upsert_policy(caller, interface, cap, qns)
            remember_policy(caller, interface, cap, qns)
            bucket = registry.replace(caller, interface, cap, qns)
            self._send_json(200, {"ok": True, "caller": caller, "interface": interface,
                                  "cap": cap, "remaining": bucket.tokens, "quantum_ns": qns})
            return

        if parsed.path == "/api/v1/invoke":
            caller = str(payload.get("caller", "")).strip()
            interface = str(payload.get("interface", "")).strip()
            status, body = handle_invoke(caller, interface)
            self._send_json(status, body)
            return

        self._send_json(404, {"ok": False, "error": "unknown path"})


class RatelimitHTTPServer(ThreadingHTTPServer):
    daemon_threads = True        # 处理线程不阻止进程退出
    request_queue_size = 256     # 200 并发突发时 accept 队列不溢出


def main() -> int:
    httpd = RatelimitHTTPServer(("127.0.0.1", PORT), Handler)
    print(f"ratelimit-system listening on http://127.0.0.1:{PORT} db={DB_PATH}", flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
        store.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
