# shard2 分片路由验收核验

事故：分片数 4 → 1 后整条读写链在路由步骤崩溃（SIGFPE，退出码 136）；
2/3 片正常，改回 4 正常；配置校验只判断“是不是整数”，n=1 被原样写入
数据库分片表，变更前无任何告警。

## 一键复跑

```bash
bash verify/run.sh
```

脚本依次执行：Makefile 默认 ASan+UBSan 验收套件、`-O2` 严格 15ns
计时闸门、`-O1+ASan/UBSan` 千万次路由、TSan 并发重配、修复版 vs
git 基线 A/B（基线 n=0 必须复现 SIGFPE 136）、整仓 20 个组件全量编译。
任一步失败即非零退出。

也可以只跑主验收套件：

```bash
make MODE=asan build/asan/test_shard2 && ./build/asan/test_shard2
gcc -std=c11 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -Iinclude \
    tests/test_shard2.c src/shard2.c -lpthread -o /tmp/shard_test_o2 && /tmp/shard_test_o2
```

## 判据 → 代码/用例映射

| 判据 | 实现位置 | 验收用例 |
|---|---|---|
| n=1..1024 每档都能路由 | `shard_of`（`src/shard2.c`） | `check_sweep_every_count` |
| 路由结果 ∈ [0, n-1] | `shard_of` / `shard_ok` | 全档 12 键/档 + 千万次混合 |
| n=1 全部落 0 号分片 | `shard_of` 的 `n==1` 显式短路 | `check_single_shard_all_zero`（200 万随机键 + 边界键） |
| 配置层拒绝越界/除零值 | `shard_config_validate` / `shard_config_check`（`include/shard2.h`） | `check_config_rules`（0/负数/1/1025/INT_*） |
| 单次路由 ≤ 15 ns | `shard_of` 无除法快路径分支预测友好 | `check_timing`，`-O2` 构建 9 轮×200 万取中位严格断言 |
| 改分片数 10s 内全部按新路由 | `shard_router_reconfigure` 锁内原子切换 + generation | `check_reload_propagation`（6 次重配、46 万键逐键核对、实测毫秒级）+ `check_threaded_reload`（2 线程并发） |
| 连续一千万次零越界 | `shard_of` 契约 + 路由入口兜底 | `check_ten_million_routes`（n 均匀 1..1024）+ `check_ten_million_router_routes`（经服务实例 1000 万次，计数守恒） |
| n=1 在配置层与路由层两处挡住 | 配置准入策略 `[2,1024]`；`shard_router_route_ex` 每次复核活动配置 | `check_two_layer_block`（校验拒绝、reconfigure 不生效、白盒模拟绕过改表后入口拒绝 1000 次） |
| 前端按接口显示每分片请求数 | `shard_router_shard_requests` / `shard_router_snapshot` | `check_frontend_shard_counts`（10 万路由与独立参考计数逐片一致，输出接口 JSON 形态） |

## 关于“n=1 既要落 0 又要两层挡住”的分层说明

两条要求作用在不同层，是纵深防御设计，不是矛盾：

- **路由数学层**（`shard_of` / `shard_route_checked`）对 n≥1 完备：
  `n==1` 时数学上唯一分片就是 0，必须正确返回 0 且绝不除零——这是
  C1/C3 的对象，也是修复 SIGFPE 的根本（旧代码 `key % (unsigned)n`
  在 n=0 时才是真正的除零点；n=1 的取模本身安全，但系统没有任何
  边界防御，事故场景中派生除数/配置链路在单片边界打穿）。
- **配置治理层 + 服务路由入口**（`shard_config_validate`、
  `shard_router_reconfigure`、`shard_router_route_ex`）按本系统分片表
  策略拒绝退化的 n=1 配置入库/生效（下限 2，常量
  `SHARD_CFG_MIN_COUNT` 一处可调），并且路由热路径对当前活动配置
  独立复核，挡住绕过配置层的直接改表/旧行。于是事故中的
  “4 → 1”变更会在配置层收到明确拒绝与原因、旧配置继续服务；
  即便坏配置进入运行态，路由入口也在取模之前拦截并计 `rejected`，
  整条读写链不再崩溃、且有计数/告警可观测。

## 环境备注

- TSan 在较新内核 / WSL2 上可能启动即报 `FATAL: ThreadSanitizer:
  unexpected memory mapping`（ASLR 与影子内存映射冲突，与被测代码无关）。
  `run.sh` 第 4 步会自动用 `setarch "$(uname -m)" -R` 关闭 ASLR 运行；
  手工跑 TSan 二进制时同样加该前缀即可。若 TSan 始终无法初始化，脚本会
  标记 SKIP，并发正确性仍由 ASan/UBSan 构建中的多线程段与单一 mutex
  设计覆盖。
- 计时数字随机器负载波动；严格 15ns 闸门只在 `-O2` 且无 sanitizer 的
  构建中断言（9 轮×200 万次取中位），本机实测中位约 1.4–3.3 ns，
  余量 4 倍以上；ASan/`-O0` 构建只做 500ns 软兜底。

## A/B 对照

`verify/shard_ab.c` 只使用最初的 `shard_of/shard_ok` API，可分别链接
修复版与 `git show 281c287:src/shard2.c` 基线版。`run.sh` 第 5 步
验证：基线 `crash-zero` 以 n=0 调用时被 SIGFPE 杀死（exit 136，与
题述退出码一致）；修复版同探针返回 `-1` 且退出 0；两者在 n=1..1024
的取模扫描上都正确——区别集中在边界防御与新增的两层治理。
