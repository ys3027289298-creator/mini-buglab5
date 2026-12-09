"""SQLite 限流表：策略表 + 令牌消耗流水表 + 批汇总表。

- rate_limit_policy   每个调用方 × 接口的额度档位（容量 / 补充量子）
- rate_limit_events   入口路径每一次判定的令牌消耗记录（限流表流水）
- rate_limit_summary  调度任务按批（默认 1 秒窗口）汇总的通过/拒绝量
"""

from __future__ import annotations

import sqlite3
import threading
import time
from pathlib import Path
from typing import Any

SCHEMA = """
CREATE TABLE IF NOT EXISTS rate_limit_policy (
    caller_id    TEXT NOT NULL,
    interface    TEXT NOT NULL,
    cap          INTEGER NOT NULL,
    quantum_ns   INTEGER NOT NULL,
    updated_at_ns INTEGER NOT NULL,
    PRIMARY KEY (caller_id, interface)
);
CREATE TABLE IF NOT EXISTS rate_limit_events (
    id           INTEGER PRIMARY KEY AUTOINCREMENT,
    ts_ns        INTEGER NOT NULL,
    caller_id    TEXT NOT NULL,
    interface    TEXT NOT NULL,
    allowed      INTEGER NOT NULL,
    tokens_after INTEGER NOT NULL,
    cap          INTEGER NOT NULL,
    quantum_ns   INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_rl_events_key_time
    ON rate_limit_events(caller_id, interface, ts_ns);
CREATE TABLE IF NOT EXISTS rate_limit_summary (
    caller_id       TEXT NOT NULL,
    interface       TEXT NOT NULL,
    window_start_ns INTEGER NOT NULL,
    window_ns       INTEGER NOT NULL,
    admitted        INTEGER NOT NULL,
    rejected        INTEGER NOT NULL,
    aggregated_at_ns INTEGER NOT NULL,
    PRIMARY KEY (caller_id, interface, window_start_ns)
);
"""


class RateLimitStore:
    def __init__(self, db_path: str | Path) -> None:
        self.db_path = str(db_path)
        if self.db_path != ":memory:":
            Path(self.db_path).parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.Lock()
        self._conn = sqlite3.connect(self.db_path, check_same_thread=False)
        self._conn.row_factory = sqlite3.Row
        self._conn.execute("PRAGMA journal_mode=WAL;")
        self._conn.execute("PRAGMA synchronous=NORMAL;")
        self._conn.executescript(SCHEMA)
        self._conn.commit()

    def close(self) -> None:
        with self._lock:
            self._conn.close()

    def upsert_policy(self, caller: str, interface: str, cap: int, quantum_ns: int) -> None:
        now = time.monotonic_ns()
        with self._lock:
            self._conn.execute(
                """INSERT INTO rate_limit_policy(caller_id, interface, cap, quantum_ns, updated_at_ns)
                   VALUES (?,?,?,?,?)
                   ON CONFLICT(caller_id, interface) DO UPDATE SET
                     cap=excluded.cap, quantum_ns=excluded.quantum_ns,
                     updated_at_ns=excluded.updated_at_ns""",
                (caller, interface, int(cap), int(quantum_ns), now),
            )
            self._conn.commit()

    def get_policy(self, caller: str, interface: str) -> sqlite3.Row | None:
        with self._lock:
            return self._conn.execute(
                "SELECT * FROM rate_limit_policy WHERE caller_id=? AND interface=?",
                (caller, interface),
            ).fetchone()

    def list_policies(self) -> list[dict[str, Any]]:
        with self._lock:
            rows = self._conn.execute(
                "SELECT caller_id, interface, cap, quantum_ns FROM rate_limit_policy ORDER BY 1,2"
            ).fetchall()
        return [dict(r) for r in rows]

    def record_event(self, ts_ns: int, caller: str, interface: str, allowed: bool,
                    tokens_after: int, cap: int, quantum_ns: int) -> int:
        """入口路径同步落一条令牌消耗记录，返回事件 id。"""
        with self._lock:
            cur = self._conn.execute(
                """INSERT INTO rate_limit_events
                     (ts_ns, caller_id, interface, allowed, tokens_after, cap, quantum_ns)
                   VALUES (?,?,?,?,?,?,?)""",
                (ts_ns, caller, interface, 1 if allowed else 0,
                 int(tokens_after), int(cap), int(quantum_ns)),
            )
            self._conn.commit()
            return int(cur.lastrowid)

    def event_counts(self, caller: str | None = None, interface: str | None = None) -> dict[str, int]:
        sql = "SELECT COUNT(*) AS n, COALESCE(SUM(allowed),0) AS ok FROM rate_limit_events"
        args: list[Any] = []
        where = []
        if caller is not None:
            where.append("caller_id=?")
            args.append(caller)
        if interface is not None:
            where.append("interface=?")
            args.append(interface)
        if where:
            sql += " WHERE " + " AND ".join(where)
        with self._lock:
            row = self._conn.execute(sql, args).fetchone()
        return {"events": int(row["n"]), "admitted": int(row["ok"]),
                "rejected": int(row["n"] - row["ok"])}

    def aggregate_once(self, window_ns: int = 1_000_000_000) -> int:
        """按 window_ns 窗口把流水批汇总进 rate_limit_summary（幂等 upsert）。"""
        now = time.monotonic_ns()
        with self._lock:
            self._conn.execute(
                """INSERT INTO rate_limit_summary
                       (caller_id, interface, window_start_ns, window_ns,
                        admitted, rejected, aggregated_at_ns)
                   SELECT caller_id, interface,
                          (ts_ns / ?) * ?, ?,
                          SUM(allowed), SUM(1 - allowed), ?
                     FROM rate_limit_events
                    GROUP BY caller_id, interface, (ts_ns / ?) * ?
                   ON CONFLICT(caller_id, interface, window_start_ns) DO UPDATE SET
                     window_ns=excluded.window_ns,
                     admitted=excluded.admitted,
                     rejected=excluded.rejected,
                     aggregated_at_ns=excluded.aggregated_at_ns""",
                (window_ns, window_ns, window_ns, now, window_ns, window_ns),
            )
            self._conn.commit()
            row = self._conn.execute("SELECT COUNT(*) AS n FROM rate_limit_summary").fetchone()
        return int(row["n"])

    def summary_totals(self, caller: str, interface: str) -> dict[str, int]:
        with self._lock:
            row = self._conn.execute(
                """SELECT COALESCE(SUM(admitted),0) AS admitted,
                          COALESCE(SUM(rejected),0) AS rejected, COUNT(*) AS windows
                     FROM rate_limit_summary WHERE caller_id=? AND interface=?""",
                (caller, interface),
            ).fetchone()
        return {"admitted": int(row["admitted"]), "rejected": int(row["rejected"]),
                "windows": int(row["windows"])}

    def latest_summary(self, caller: str, interface: str) -> dict[str, Any] | None:
        with self._lock:
            row = self._conn.execute(
                """SELECT * FROM rate_limit_summary
                   WHERE caller_id=? AND interface=? ORDER BY window_start_ns DESC LIMIT 1""",
                (caller, interface),
            ).fetchone()
        return dict(row) if row else None
