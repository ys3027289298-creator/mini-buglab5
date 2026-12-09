# mini-buglab5

系统与存储组件，缺陷在运行时暴露。

```bash
make run          # 构建并运行全部 20 个组件的测试（默认 ASan+UBSan）
```

## ratelimit（令牌桶限流）验收

`src/ratelimit.c` 修复了旧实现 `rl2_take` 中 `last` 从不更新、同一时刻
重复补充令牌的缺陷；正确记账为线性补充并按已入账量子推进时间戳、结转零头。
`tests/test_ratelimit.c` 把任务书八条合格线落成 52 万余项可判定检查：

- 同一时刻 200 连打、cap=4 → 恰好通过 4（基线演示行保留）；
- 21 档请求分布（全打一点 → 均匀摊开一秒）计数与线性台账精确一致，
  端点复现题述 **4 vs 10（2.5 倍）**；
- 补充/扣减单次耗时在 `-O2` 千万次批量最佳轮下均 ≤ 10 ns；
- 连续 10,000,000 次调用后通过量与时间严格成正比（`pass = cap + 时间/量子`）；
- 容量 4→10240 的 2560 个算术档 + 13 个代表档全部满足；
- `-O0`/ASan/TSan 构建下计时门按惯例豁免，功能门全部硬判。

一键总闸（O2 严格门 + ASan/UBSan + TSan + 全量 `make run` + 系统层冒烟）：

```bash
tests/ratelimit_gate.sh
```

服务端系统层（入口限流 + SQLite 限流表 + 调度批汇总 + 前端额度面板）见
[`ratelimit_system/`](ratelimit_system/README.md)，端到端冒烟：

```bash
bash ratelimit_system/run_smoke.sh   # 含 200 并发突发恰过 4、时间戳回放预言机、落库与汇总校验
```

各组件原始演示测试仍由 `make run` 统一执行；评测日志输出到
`artifacts/acceptance/`。
