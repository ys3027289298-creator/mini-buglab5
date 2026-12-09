"""线性令牌桶核心（与 C 组件 include/ratelimit.h + src/ratelimit.c 同一语义）。

时间由调用方以单调纳秒注入；补充按整量子向下取整，时间戳只推进已入账
的量子（last += add * quantum_ns），不足一个量子的零头结转到下次——
这正是修复“last 从不更新 / 简单 last=now 丢零头”两类缺陷的正确记账法，
保证长期通过量与时间严格成正比。
"""

from __future__ import annotations

import threading
from dataclasses import dataclass


@dataclass
class TokenBucket:
    cap: int
    quantum_ns: int
    tokens: int = 0
    last: int = 0

    def __post_init__(self) -> None:
        if self.cap < 0:
            raise ValueError("cap must be >= 0")
        self.quantum_ns = max(1, int(self.quantum_ns))
        if self.tokens == 0:
            self.tokens = self.cap  # 初始满桶：同一时刻突发最多通过 cap 个

    def refill(self, now_ns: int) -> int:
        """按 now 线性补充令牌，返回本次入账数（受 cap 截断）。"""
        elapsed = now_ns - self.last
        if elapsed <= 0:
            return 0
        add = elapsed // self.quantum_ns
        if add <= 0:
            return 0
        self.tokens = min(self.cap, self.tokens + add)
        # 验收线 3：补充之后时间戳必须更新；只推进已入账量子，保留余量。
        self.last += add * self.quantum_ns
        return add

    def consume(self) -> bool:
        if self.tokens <= 0:
            return False
        self.tokens -= 1
        return True

    def take(self, now_ns: int) -> bool:
        """入口路径一次请求：先补充再扣减，返回是否放行。"""
        self.refill(now_ns)
        return self.consume()

    @property
    def refill_per_sec(self) -> float:
        return 1_000_000_000.0 / self.quantum_ns


class BucketRegistry:
    """按 (caller_id, interface) 持有独立桶，每键一把锁保证入口判定原子。"""

    def __init__(self) -> None:
        self._buckets: dict[tuple[str, str], TokenBucket] = {}
        self._locks: dict[tuple[str, str], threading.Lock] = {}
        self._guard = threading.Lock()

    def _key(self, caller: str, interface: str) -> tuple[str, str]:
        return (caller, interface)

    def lock_for(self, caller: str, interface: str) -> threading.Lock:
        key = self._key(caller, interface)
        with self._guard:
            lock = self._locks.get(key)
            if lock is None:
                lock = threading.Lock()
                self._locks[key] = lock
            return lock

    def get_or_create(self, caller: str, interface: str, cap: int, quantum_ns: int) -> TokenBucket:
        key = self._key(caller, interface)
        with self._guard:
            bucket = self._buckets.get(key)
            if bucket is None:
                bucket = TokenBucket(cap=cap, quantum_ns=quantum_ns)
                self._buckets[key] = bucket
            return bucket

    def replace(self, caller: str, interface: str, cap: int, quantum_ns: int) -> TokenBucket:
        """策略变更后用新档位重建满桶。"""
        key = self._key(caller, interface)
        bucket = TokenBucket(cap=cap, quantum_ns=quantum_ns)
        with self._guard:
            self._buckets[key] = bucket
        return bucket

    def snapshot(self) -> list[dict]:
        with self._guard:
            items = [(k, b) for k, b in self._buckets.items()]
        out = []
        for (caller, interface), b in items:
            with self.lock_for(caller, interface):
                out.append({
                    "caller": caller,
                    "interface": interface,
                    "cap": b.cap,
                    "remaining": b.tokens,
                    "quantum_ns": b.quantum_ns,
                    "refill_per_sec": round(b.refill_per_sec, 3),
                })
        return out
