# heartbeat 验收

主备心跳误判修复与八道门验收。运行：

```bash
bash acceptance/run_acceptance.sh
```

记录写到 `artifacts/acceptance/record_*.txt`，每份记录自带 `VERDICT: PASS/FAIL`，
脚本在四份记录全部 PASS 时以 `ACCEPTANCE: PASS` 结束并返回 0，否则返回 1。
干净检出（`make clean && rm -rf build/accept`）后一次跑通约 20–30 秒。

## 事故根因

`src/heartbeat.c` 旧判据把心跳间隔直接当成判定阈值，且零容差：

```c
void hb_init(hb_t *h, long interval) { h->interval = interval; ... }
int hb_alive(const hb_t *h, long now) {
    return (now - h->last) < h->interval;   /* I=10s, T=10s：超一个间隔就判死 */
}
```

事故当周配置未动：心跳间隔 I=10s、判定阈值 T=10s。但心跳挂在服务端选主
路径上、还要写心跳表，周一早高峰的调度/选主串行/落库排队让“相邻两次
**已处理**心跳”的间隔越过 I——日志里三十余次“主节点失联”中，主节点在
被判失联后约 2 秒就到达了下一次心跳（压测模型复现的最大到达间隔约
13.2s、最大路径延迟约 3.4s，与该现象同量级）。周二把 I 改成 5s 想加快
发现，心跳频率翻倍使选主路径与心跳表压力翻倍，误切反而升到六十几次；
周三改回 10/10 后回到四十几次——证明问题不在间隔大小，而在 `T=I` 且
没有任何容差与配置不变量。

## 修复契约

`include/heartbeat.h` / `src/heartbeat.c` 在保留原 API
（`hb_init/hb_beat/hb_alive(const hb_t*)/hb_misses`，字段
`last/interval/misses` 不变）的前提下，把“阈值”显式建模并做配置归一化。
任务书第 8 条要求 **任意 (T,I) 配置下前三条（含“3I 内发现”）同时成立**，
因此有效时限不能简单取 `max(T,3I)`（T 过大会把发现拖过 3I），而是归一化
到可证明的契约包络：

```
D = (T <= 0) ? 3I : clamp(T, 2I, 3I)     存活判据 alive iff (now - last) < D
```

- **上界 3I** 是门 2 的发现硬上界：无论运维把 T 配成多大，`D <= 3I`，
  真失联节点在最后一次心跳后不晚于 3I 被判死（严格小于边界：
  `now-last == D` 即判死，`at=3I` 对任意配置都必判死）。
- **下界 2I** 是容差地板：给选主路径串行/落库排队/调度抖动留足一个
  间隔的余量（事故压测复现的最坏相邻到达间隔约 1.3I；I 扫档富模型
  最大约 1.19I），T 再小（如 I=60s,T=1s）也抬到 2I=120s，按时心跳
  不会被误杀。T 落在 `[2I,3I]` 内时尊重运维配置（如 I=10s,T=25s → D=25s）。
- 于是 `(T,I)` 任意正数组合下门 1/2/3 由归一化规则本身保证；验收再以
  720 个笛卡尔配置 + 2000 个随机配置逐一验证包络不变量、`D` 边界、
  `at=3I` 必判死和 ≤1.2I 抖动流全程存活。
- `hb_alive` 是 O(1) 纯整数判定（减法 + 包络比较），无锁、无分配、
  无系统调用；另提供 `hb_init_cfg/hb_configure/hb_set_threshold/
  hb_start/hb_check` 与 `hb_deadline/hb_judgments/hb_suspect_edges/hb_beats`
  供带阈值配置、选主循环状态化判定（misses/失联边沿，对应切换留档）使用。

## 八道门与覆盖方式

| 门 | 任务书指标 | 测试中的覆盖 | 记录 |
|----|-----------|--------------|------|
| 1 | 按时心跳不得判失联 | 契约向量（at=12 旧码误判、新码存活）；周期流每次心跳前一刻检查；60 档抖动/排队流零误判；2720 配置边界 | record_1/3 |
| 2 | 真失联 ≤3I 发现 | I=1..60s 每档精确边界 `3I-1 存活 / 3I 判死`（含 T=I 事故式配置）；N 扫档中死亡节点实测发现时延 ≤3I+tick | record_1/3 |
| 3 | 误判率 ≤1e-4 | 6 种间隔 ×N=64×30min 压测共 4,262,784 次扫描判定、209,790 个心跳机会，新判据 0 误判（零事件 95% 泊松上界 1.43e-5）；同一到达流旧判据误判率 3.7e-3、误切 15,154 次作对照 | record_1/3 |
| 4 | I=1..60s 每档满足 1/2 | 秒单位精确边界 60 档 + 毫秒级选主路径仿真 60 档（每档 4 节点、含 stall/排队，最大间隔均 <3I） | record_1/3 |
| 5 | 一次判定 ≤10µs | 9 批×200 万次批量计时取最优/中位 + 200,001 次逐次采样分位；`-O2` 下 hb_alive best=1ns/median=1ns，hb_check best=2ns；ASan(-O1) 下 best=4ns/median=8ns；预算 10000ns 有三个数量级余量 | record_2（+record_1/3/4） |
| 6 | 连续一天误判为 0 | 虚拟 24h 三场景：N=1024,I=10s（8,847,361 心跳 / 88,474,624 次扫描）、N=16,I=1s、N=3,I=60s，新判据误切与误判扫描均为 0；同流旧判据分别误切 168,197 / 44,390 / 600 | record_1/3 |
| 7 | N=3..1024 每档满足前六条 | 1022 档逐档集群仿真（I=10s、60s、末节点 20s 死亡），每档断言零误判 + 3I 边界 + 发现时延 ≤3I+tick；最大实测发现时延 30,986ms（上界 31,000） | record_1/3 |
| 8 | 任意 T,I 配置满足前三条 | I=1..60 × T∈{0,1,2,3,5,10,15,30,60,120,600,3600}s 共 720 配置 + 2000 随机对；每对校验 `D=clamp(T,2I,3I)` 包络、`D-1 存活/D 判死`、`at=3I 必判死`（门2 不被 T 拖过 3I）、≤1.2I 抖动按时流全程存活（门1）；极端对 (60s,1s)→D=120s(2I)、(1s,3600s)→D=3s(3I)、(10s,25s)→25s | record_1/3 |

事故复现（`repro` 子命令，也包含在 `all` 内）：16 节点、I=T=10s、
共享选主/落库串行路径 + 0.2–2.5s 路径阻塞的确定性压测模型，连跑 7 天，
旧判据（`gap < I`）每周产生 35,124 次误切边沿（日均约 5,000，压测放大
了机制），新判据 0；周二 I=5s 同种子下旧判据误切 10,013 vs I=10s 的
5,012，复现“间隔减半、误切翻倍”的趋势。模型参数与事故现象同量级，
压测一轮即可复现缺陷；修复后同一模型全绿。

## 仿真模型说明

验收不依赖真实数据库/前端，而是在 `tests/test_heartbeat.c` 内建了一个
确定性（xorshift 种子）的事件/ tick 混合仿真器，按任务描述还原架构关键
路径：节点按 I 周期发心跳并在相位上错开；心跳进入服务端同一条串行
路径（选主临界区 + 心跳表写入，服务 1–4ms，FIFO 排队）；路径被选主/
GC 式 stall 窗口阻塞（0.2–2.5s）；检测器按 tick 扫描，心跳以**处理
完成时间**喂给 `hb_beat`（对应“落心跳表后更新最后时间”）。同一到达流
并行喂给新判据与旧判据做公平对照。24h/千节点等长周期用虚拟时钟压缩
（N=1024 整日 8847 万次扫描的仿真墙钟：-O2 约 0.3–1.8s，ASan 约 2.5s，
视同机负载），因此“连续一天零误判”可在验收中直接、重复地判定。

计时门采用实验室既有方法：多批 `CLOCK_MONOTONIC` 批量计时取最优批均值
判定，以抵抗同机并行任务的调度抖动（验收时该机有十余个并行会话，
loadavg 28–39 / 16 核）；另附 20 万次逐次采样的 min/p50/p99/p999/max。
逐次 max 偶发数百微秒–数毫秒级尖峰是测量线程被抢占所致（两次
clock_gettime bracketing 了调度延迟），不是判定本身的成本；判定成本以
批量最优/中位与 p50 为准：最终记录中 `-O2` 的 hb_alive 最优批
best=1ns、中位 1–3ns，hb_check best=1–2ns；ASan+UBSan(-O1) 下
hb_alive best=7ns/中位 9ns，逐次 p50=32ns，相对 10000ns 预算有三个
数量级以上余量。

## 记录

- `artifacts/acceptance/record_1_gate_asan.txt`：ASan+UBSan(-O1) 全量八道门；
- `artifacts/acceptance/record_2_perf_o2.txt`：-O2 计时门；
- `artifacts/acceptance/record_3_gate_o2.txt`：-O2 全量八道门；
- `artifacts/acceptance/record_4_make_modes.txt`：仓库 Makefile
  `MODE=asan`（默认 -O0+san）与 `MODE=plain`（-O0）构建并运行
  `build/{asan,plain}/test_heartbeat`，各出现一次 `verdict=PASS`。

单独运行各子集：`./build/accept/heartbeat_gate_o2 all|perf|repro|fpr|long|matrix|sweep|nodes|quick`。

## 备注

仓库其余 19 个组件保持原样；`make run` 全量回归中 `test_heartbeat`
`exit=0/verdict=PASS`。既有 `test_deque2` 的 ASan 栈溢出与
`test_varint2` 的 UBSan 移位告警是其他组件的植入缺陷，与本组件无关。
