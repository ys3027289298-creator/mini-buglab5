# ratelimit_system —— 服务端入口限流参考实现

与仓库 C 组件 `include/ratelimit.h` / `src/ratelimit.c` 同一套**线性令牌桶**
语义，补齐任务书描述的服务端系统层：

```
调用方 ──HTTP──> 服务端入口 (server.py)
                   │  按 (caller, interface) 取桶：线性补充 + 原子扣减
                   │  策略档内存缓存（rate_limit_policy 表持久化）
                   ▼
             SQLite 限流表 rate_limit_events（每次判定一条消耗记录）
                   │
                   ▼
        调度任务 aggregate.py 按批（默认 1s 窗口）汇总
                   ▼
             rate_limit_summary（通过/拒绝，幂等 upsert）
                   │
                   ▼
        前端 static/index.html 轮询 /api/overview
        按调用方 × 接口显示剩余令牌 / 容量 / 补充速率 / 窗口通过拒绝
```

## 运行（仅需 Python 3.10+ 标准库 + sqlite3）

```bash
bash run_smoke.sh          # 一键：起服务 -> 200 突发 + 200 摊开 -> 落库/汇总/接口/页面校验
```

手动分步：

```bash
python3 server.py                         # 默认 127.0.0.1:18091，库 data/ratelimit.db
python3 smoke.py                         # 端到端冒烟（另开终端）
python3 aggregate.py --once              # 跑一批汇总
python3 aggregate.py --loop --interval 2 # 常驻调度任务，每 2 秒一批
# 浏览器打开 http://127.0.0.1:18091/       # 额度面板
```

接口：

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api/health` | 健康检查 |
| POST | `/api/admin/policy` | 设置 `{caller, interface, cap, quantum_ns}` 档位 |
| POST | `/api/v1/invoke` | 入口请求 `{caller, interface}`；200 放行 / 429 限流，响应含 `remaining`、服务端 `ts_ns` |
| GET | `/api/quota?caller=..&interface=..` | 单个调用方×接口的剩余额度 |
| GET | `/api/overview` | 全部键的实时额度 + 流水计数 + 最近汇总（前端数据源） |

## 记账规则（与 C 实现一致）

- 初始满桶 `tokens = cap`：同一时刻的突发最多通过 `cap` 个；
- 线性补充：`add = (now - last) // quantum_ns`；
- 补充后时间戳按**已入账量子**推进 `last += add * quantum_ns`，不足一个
  量子的零头结转下次——避免“`last` 从不更新导致同刻重复补充”和
  “`last = now` 丢掉零头导致高密度调用永远补不到令牌”两类缺陷；
- 桶容量封顶，超出容量的补充丢弃；判定在每键锁内原子完成。

## 与八条验收线的对应

| 验收线 | C 门槛 `tests/test_ratelimit.c` | 系统层 `smoke.py` |
|---|---|---|
| 1 一秒窗通过量受限 | G1 21 档分布台账 `pass == cap + floor(W/q)` | 时间戳回放预言机 |
| 2 令牌线性补充 | G2 多速率累计/零头结转 | `rlcore` 同一实现 + 回放一致 |
| 3 补充后时间戳更新 | G3 时间戳推进序列 | 响应 `ts_ns` 记账回放 |
| 4 同刻 200 连打 ≤ 容量 | G4/G8 W=0 档 `pass=4` | 200 并发慢档恰过 4 |
| 5 补充/扣减 ≤ 10ns | G5 `-O2` 千万次批量最佳轮硬判 | —（C 组件指标） |
| 6 千万次后通过量与时间成正比 | G6 恰好 10,000,000 次 `pass=10004` | — |
| 7 容量 4..10240 每档 | G7 2560 算术档 + 13 代表档百万次 | 策略表支持任意 cap |
| 8 分布点到均匀每档 | G8 21 档 W=0..1000ms | 题述 4/10/2.50 核心复现 |

C 门槛总闸：`../tests/ratelimit_gate.sh`（O2 严格计时 + ASan/UBSan + TSan +
全量 `make run` + 本系统冒烟），日志在 `../artifacts/acceptance/`。
