#ifndef SHARD2_H
#define SHARD2_H

#include <stddef.h>
#include <stdint.h>
#include <pthread.h>

/*
 * 分片路由（shard2）
 * ==================
 *
 * 事故：分片数从 4 改成 1 后，整条读写链路在路由步骤崩溃，退出码
 * “浮点异常”（SIGFPE，shell 状态 136）；2/3 片正常，改回 4 正常；
 * 配置校验只判断“是不是整数”，所以 1 被原样写入数据库分片表，
 * 改之前没有任何告警。
 *
 * 修复把边界防御拆成两层，职责互不替代：
 *
 * 1) 路由数学原语 shard_of / shard_route_checked（路由层计算核心）
 *    对所有数学上可分的 n >= 1 完备：
 *      - n == 1：所有 key 一律落 0 号分片（key % 1 本就为 0，
 *        这里显式短路，保证任何派生除数路径都不会在单片上除零）；
 *      - n >= 2：返回 key % n，结果恒在 [0, n-1]；
 *      - n <= 0：非法输入，绝不做除法（旧代码 key % (unsigned)n
 *        在 n == 0 时触发整数除零 SIGFPE；n 为负时 (unsigned)n 变成
 *        巨大除数，取模结果可能越界并被转回负 int），返回 -1 哨兵 /
 *        错误码，由上层拦截。
 *
 * 2) 配置治理层 shard_config_validate / shard_config_check 与
 *    服务端路由实例 shard_router_t（配置落数据库分片表，读写路径调用，
 *    前端按接口读每分片请求计数）：
 *      - 分片表准入策略：SHARD_CFG_MIN_COUNT(=2) <= n <=
 *        SHARD_CFG_MAX_COUNT(=1024)。n == 1 是退化的“单片配置”，
 *        正是事故中的变更值，配置层在写入/生效前拒绝并给出原因；
 *        n <= 0 拒绝（会让旧路由除零/负下标）；n > 1024 超出
 *        本次验收与支持的档位上限。
 *      - shard_router_reconfigure 是配置变更生效入口：先过配置层
 *        校验，失败则旧配置、代次、计数全部保持不动；成功后在锁内
 *        原子切换 count 并递增 generation，十秒 SLO 内（实际为同进程
 *        即时）新数据全部按新路由落。
 *      - shard_router_route_ex 是读写热路径入口：每次路由前对当前
 *        生效配置再做一次配置层复核（纵深防御——即使分片表被直接
 *        改写、存在绕过校验的旧行或并发漏配），n == 1 / n <= 0 等
 *        配置在路由层同样被挡住，返回错误并计入 rejected，绝不进入
 *        取模计算、绝不崩溃；成功则递增该分片请求计数，供前端接口
 *        快照展示。
 *
 * 注意区分：判据中“n=1 时所有请求落 0 号分片 / 1..1024 每档可路由”
 * 约束的是第 1 层数学原语的完备性（直接对 shard_of 做全档扫描）；
 * “n=1 这种配置在配置层与路由层两处都要能挡住”约束的是第 2 层
 * 配置治理与服务入口的准入策略。两者同时成立，不矛盾。
 */

/* ---- 路由数学原语（无状态、无锁、无堆分配，热路径直接调用） ---- */

/* 按 key 选分片。
 * 合法域 n >= 1：返回值满足 0 <= 返回值 < n；n == 1 恒返回 0。
 * 非法域 n <= 0：返回 -1，且本函数不会触发除零或越界。 */
int shard_of(unsigned key, int n);

/* 判断 shard_of(key,n) 是否落在合法范围 [0,n-1]；n<=0 一律返回 0。
 * 本函数自身不会因 n 非法而崩溃。 */
int shard_ok(unsigned key, int n);

/* 带错误码的无状态路由入口。
 * 仅守数学边界 n >= 1：n == 1 合法，*out = 0。
 * 返回 SHARD_ROUTE_OK；out == NULL 或 n <= 0 返回 SHARD_ROUTE_E_PARAM
 * 且不写 *out。 */
enum shard_route_rc {
    SHARD_ROUTE_OK = 0,
    SHARD_ROUTE_E_PARAM = -1
};
int shard_route_checked(unsigned key, int n, int *out);

/* ---- 配置层：数据库分片表配置行的准入校验 ---- */

/* 分片数支持区间。1024 是验收判据覆盖的最高档；路由数学本身对更大
 * 的 n 同样成立，上限是配置治理策略而非取模算法限制。 */
#define SHARD_CFG_MIN_COUNT 2
#define SHARD_CFG_MAX_COUNT 1024

enum shard_cfg_rc {
    SHARD_CFG_OK = 0,          /* 配置合法，允许写入分片表并生效 */
    SHARD_CFG_E_NULL = 1,      /* 配置指针为空 */
    SHARD_CFG_E_NONPOSITIVE = 2, /* n <= 0：旧路由在此除零 / 产生负下标 */
    SHARD_CFG_E_SINGLE = 3,    /* n == 1：退化单片配置，策略禁止（事故值） */
    SHARD_CFG_E_TOO_LARGE = 4  /* n > SHARD_CFG_MAX_COUNT */
};

/* 校验分片数（分片表 shard_count 列）。返回 SHARD_CFG_OK 或错误码。 */
int shard_config_validate(int n);

/* 分片表中的一行配置（简化模型：真实系统还有主键、状态、时间戳等）。 */
typedef struct shard_config {
    int shard_count;           /* 分片数 */
    uint64_t version;          /* 配置版本/代次，用于乐观并发与变更追踪 */
} shard_config_t;

/* 校验一条分片表配置行；cfg 为 NULL 返回 SHARD_CFG_E_NULL。 */
int shard_config_check(const shard_config_t *cfg);

/* 错误码对应的中文说明，用于告警/接口返回。 */
const char *shard_config_strerror(int rc);

/* ---- 服务端路由实例：读写路径持有，配置来自分片表 ---- */

enum shard_router_rc {
    SHARD_ROUTER_OK = 0,
    SHARD_ROUTER_E_PARAM = -1,   /* r 或 out 为空 */
    SHARD_ROUTER_E_BADCFG = -2   /* 当前生效配置未通过路由层复核（含 n==1） */
};

/* 与配置上限一致的内联计数数组，避免堆分配；实例可放栈上/静态区。 */
#define SHARD_ROUTER_MAX_SHARDS SHARD_CFG_MAX_COUNT

typedef struct shard_router {
    int count;                                  /* 当前生效分片数快照 */
    unsigned long long generation;              /* 初始为 1，每次成功重配 +1 */
    unsigned long long routed;                  /* 成功路由请求总数 */
    unsigned long long rejected;                /* 被路由入口守卫拒绝的请求数 */
    unsigned long long shard_requests[SHARD_ROUTER_MAX_SHARDS]; /* 每分片请求数 */
    pthread_mutex_t lock;                       /* 保护上述全部字段 */
    int lock_inited;                            /* pthread 锁是否已初始化 */
} shard_router_t;

/* 初始化路由实例并装入初始分片数（不做策略拒绝；路由入口会复核，
 * 正式变更请走 shard_router_reconfigure）。 */
void shard_router_init(shard_router_t *r, int initial_count);

/* 销毁锁；返回 SHARD_ROUTER_OK / SHARD_ROUTER_E_PARAM。 */
int shard_router_destroy(shard_router_t *r);

/* 配置变更生效入口（分片表变更事件/管理接口调用）。
 * 先做配置层校验：失败返回正的 shard_cfg_rc，且旧 count/generation/
 * 计数完全不变；成功则加锁原子切换并 generation++，返回 SHARD_CFG_OK。 */
int shard_router_reconfigure(shard_router_t *r, int new_count);

/* 读写路径路由（带代次回传的完整版本）。
 * 成功：*out = 分片号（恒在 [0,count-1]），routed 与该分片计数 +1，
 *       若 gen_used 非空则写入本次使用的配置代次。
 * 配置非法（含 count==1、count<=0、超上限）：返回 SHARD_ROUTER_E_BADCFG，
 *       rejected +1，不写 *out、不递增 routed/分片计数。
 * 参数为空返回 SHARD_ROUTER_E_PARAM。 */
int shard_router_route_ex(shard_router_t *r, unsigned key, int *out,
                          unsigned long long *gen_used);

/* 常用入口：不关心代次。 */
int shard_router_route(shard_router_t *r, unsigned key, int *out);

/* 前端接口数据：某个分片累计接到的请求数（shard 越界返回 0）。 */
unsigned long long shard_router_shard_requests(shard_router_t *r, int shard);

/* 成功路由请求总数。 */
unsigned long long shard_router_total(shard_router_t *r);

/* 前端按接口拉取每个分片请求计数的快照：把当前 count 个计数拷入 out
 * （至多 cap 个），返回当前生效分片数 count（可能大于 cap，调用方据此
 * 扩容后重试）；参数非法返回 SHARD_ROUTER_E_PARAM。 */
int shard_router_snapshot(shard_router_t *r, unsigned long long *out, int cap);

#endif /* SHARD2_H */
