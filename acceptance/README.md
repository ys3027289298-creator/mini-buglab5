# btree2 有序节点修复与八道门验收

运行：

```bash
bash acceptance/run_acceptance.sh
```

脚本会构建四组二进制（-O2 全量门、-O2 `perf` 计时门、ASan+UBSan 全量门、
缺陷版负面对照及其消毒构建），并把五份相互独立的记录写到
`artifacts/acceptance/record_*.txt`。每份记录末尾有 `VERDICT: PASS/FAIL`；
五份全部符合预期时脚本以 `ACCEPTANCE: PASS` 和退出码 0 结束，否则退出码 1。

## 题述事故

容量 4 的有序节点里连续插五个键，第五个进去后第一个查不到，节点报的键数还是 4；
没有任何越界报错；上层按节点做去重，被挤掉的键重插一次后，去重表多出一条重复行。

`acceptance/baseline_incident.c` 是这一缺陷类的独立复现（不链接正式实现）：
固定 4 槽升序数组，满员后新键不返回失败，而是把第一个键左移挤掉再插入。
它在同一组事故断言下的实测输出是：

```
baseline: after insert 1..5 n=4 keys=2 3 4 5
  defect reproduced: first key 1 lost after fifth insert
baseline: dedup table rows=6: 1 2 3 4 5 1
  defect reproduced: duplicate row for evicted key in dedup table
baseline: descending seq n=4 keys=2 6 8 10
  defect reproduced: smallest key 4 evicted by fifth insert
baseline_defects=4 (negative control correctly fails the gates)
verdict=FAIL
```

所有访问都在数组界内，所以 ASan+UBSan 构建同样只报逻辑缺陷、没有内存报告
（记录 `record_5_baseline_rejected.txt` 末尾 `baseline_asan_sanitizer_clean=yes`），
与题面“越界的报错一次都没有”吻合。验收脚本要求这个负面对照必须判负，
用来证明门套件抓得住这类缺陷，而不是对任何实现都放行。

## 基线组件的问题与修复

基线 `btree2` 是“固定阶 B 树节点”的最小骨架：容量写成编译期常量 `BK=4`，
键数组内嵌在 `bnode_t` 里，插入用从 `n` 开始的线性后移。它对“恰好 4 个槽、
只跑自带演示序列”的路径有 `n >= BK` 守卫，自带演示能通过；但对照本题的完整
验收契约，它有四个硬伤：

1. **容量不可配**：`key[BK]` 写死 4，公开结构体无法承载 4..1024 每一档，
   更放不下题目的 1000 键与 100 万键规模。
2. **满员契约不完整**：没有“满且新键 → 返回失败且状态零改变”的明确契约与
   逐字节不变量验证；组件注释自己标记的“满了之后挪位多挪一格”正是挤掉
   头部键、计数仍为容量值这一类事故的边界来源。
3. **重复键会产生重复槽位**：线性移位用严格 `>` 比较，重复键也会 `n++`，
   与“每个键只出现一次”的去重语义冲突。
4. **性能口径不达标**：线性查找 + 逐格搬移（`O(n)` 每插入）在千键随机顺序
   下不满足 50ns 闸门；修复改用二分定位 + `memmove`，`-O2` 实测中位 4–24ns。

修复把 `btree2` 重写为**容量运行时可配的动态有序节点**（`include/btree2.h`、
`src/btree2.c`）：

- `bnode_init(n, cap)` 按容量分配升序键缓冲（带 `cap * sizeof(int)` 溢出兜底），
  `bnode_free` / `bnode_clear` 管理生命周期与压测复用；
- `bnode_insert` 先做二分下界定位并判重：已存在键幂等返回 1、计数不变；
  新键且 `n >= cap` 时**直接返回 0，不碰任何槽位**；否则用 `memmove`
  把插入点右侧整体右移一格后写入，`n` 恰好加一；
- `bnode_find` 二分查找返回下标，`bnode_count` / `bnode_cap` 直接读唯一计数
  真相 `n` / `cap`；所有函数对 NULL 与未初始化节点安全。

这样“插进去的每个键之后都能查到、键数永不超容量、满员插入失败而不挤掉”
是由不变量和代码顺序保证的，而不是靠调用方小心。

## 八道门与覆盖

| 门 | 题目目标 | 覆盖位置 |
|----|----------|----------|
| G1 | cap=4 五键事故：第五个失败、第一个不丢、去重链路无重复 | `tests/test_btree2.c` `gate_incident`：升序 1..5、自带降序序列、`上层 ingest` 链路（含被挤键重插），拒绝后 `memcmp` 快照 |
| G2 | 任意时刻键数 ≤ 容量 | 所有门每次插入后断言 `n == count` 且 `n <= cap` |
| G3 | 超容量插入返回失败、不挤掉已有键 | G1 快照比对；G6 每一档填满后插 `c+100000` 并逐字节比对 |
| G4 | 单次插入 ≤ 50ns | `gate_perf`：121 轮批计时取每键中位耗时，另对容量 4..1024 共 1021 档逐档降序满挪计时（7 轮取中位）；-O2 严格断言，ASan/-O0 软记录（`record_2` 为权威数据） |
| G5 | 连续 1000 键全可查且只出现一次 | `gate_thousand`：0..999 随机排列、严格升序扫描、下标与键值一致、整批重放幂等；端到端两轮流灌去重表恰好 1000 行无重复 |
| G6 | 容量 4..1024 每一档满足前四条 | `gate_capacity_sweep`：**逐档 1021 个容量**，降序最长挪位填满、逐键计数、全量查找、满员拒绝、快照不变；另对 10 个代表档做随机排列 |
| G7 | 键 1..1000000 每一档满足前两条 | `gate_scale`：1..16 稠密档 + 几何阶梯（含 1000000、1048576）每档全量查找；另有单节点 1→1000000 连续增长，逐档核对计数/新键，每 10 万档全量核对；4096 随机顺序 |
| G8 | 压满前后报数与实际相符 | `gate_count_accounting`：cap=7 逐次计数、压满/拒绝/`clear` 复用、`init(0/-3)` 与 NULL 防御 |
| G9 | 压测下不变量不破坏 | `gate_stress`：2000 轮 × 200 次随机混合操作（重复/满员/查找），带参考位图与周期性升序/可查校验 |

套件共约 134.7 万项断言，-O2 全量运行约 0.6 秒；ASan+UBSan（-O1）与
Makefile 默认 ASan（-O0）、`MODE=plain`（-O0）三种构建均 `verdict=PASS`、
退出码 0，无任何消毒报告。

## 计时方法与实测

计时口径：每轮在计时区外 `bnode_init`（malloc 不计入），计时区内连续插入
`m` 个**预生成**键（不含随机数生成），两次 `CLOCK_MONOTONIC` 读数之差除以
`m` 得到本轮每键耗时；跑 121 轮后取中位数。取中位数是为了抵抗同机并行任务
的调度抖动（验收机同时跑着十几个作业，`/proc/loadavg` 常在 10–28）。
单次 `clock_gettime` 夹一个插入的样例法在本机有 ~21ns 的读钟脚手架开销，
会把中位成本抬高到 50ns 附近，因此不采用；批计时中位数与仓库同类验收
（timeout2 门 5）口径一致，测的就是紧凑调用循环里一次插入的真实成本。

最终一次 `record_2_perf_o2.txt` 的中位数（闸门 50ns；本机不断跑其他作业，
数值随负载在 7–13ns 区间浮动，余量均 >3 倍）：

| 场景 | 中位 ns/插入 |
|------|-------------|
| cap=1024，1000 键随机排列（G5 workload） | 9.44 |
| cap=1024，512 键降序（每次满挪） | 11.37 |
| cap=4，4 键（题述节点） | 7.50 |
| cap=16 / 64 / 256 随机 | 7.50 / 7.39 / 9.62 |

容量逐档（4..1024 共 1021 档、每档 7 轮降序满挪）在同一份记录里
`PERF-CAPSWEEP worst_median` 约 23ns，全部档位中位数均低于 50ns。
各场景中位数均有 3 倍以上余量。记录里同时保留 p90/p99/max，能看到
调度抢占造成的长尾（个别轮次毫秒级），但不影响中位数闸门。
ASan 构建下同一批场景中位约 30–420ns（插桩+ -O1），按约定只记录不判定；
权威结论以 `-O2` 记录为准。

## 记录说明

- `record_1_gate_asan.txt`：ASan+UBSan 全部门，要求 rc=0、`verdict=PASS`、无消毒模式命中；
- `record_2_perf_o2.txt`：`test_btree2 perf`，G4 严格 50ns；
- `record_3_gate_o2.txt`：-O2 全部门（计时同样严格）；
- `record_4_make_modes.txt`：仓库 Makefile `MODE=asan` 与 `MODE=plain`
  构建并运行 `test_btree2`，外加 `make run` 全部 20 个组件的回归输出；
- `record_5_baseline_rejected.txt`：负面对照（-O2 与 ASan），要求判负且无内存报告。

`make run` 全量回归里 `tests/test_deque2` 在默认 ASan 模式下退出码为 1，
是该组件自身植入的负下标缺陷被 ASan 捕获（`q->v[q->lo % DQ]` 在
`lo=-1` 时越界），与本次 btree2 修改无关；btree2 自身在两种 Makefile
模式下均 `exit=0`、`verdict=PASS`。
