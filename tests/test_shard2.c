/*
 * shard2 分片路由的验收测试，逐条对应题目判据：
 *
 *   C1 分片数 n=1..1024 每一档都能路由；
 *   C2 路由结果恒落在 [0, n-1]；
 *   C3 n=1 时所有请求落到 0 号分片（数学原语层）；
 *   C4 配置层必须拒绝会让路由越界/除零的值；
 *   C5 单次路由耗时 <= 15ns（-O2 非插桩构建下严格断言；ASan/UBSan、
 *      -O0 构建只做合理性兜底，硬闸门由 verify/run.sh 的 -O2 构建执行）；
 *   C6 改分片数之后 10 秒内新数据全部按新路由落（代次 + 逐键核对 +
 *      多线程并发重配）；
 *   C7 连续路由一千万次没有一次越界（混合 n=1..1024，另加一千万次
 *      服务端路由实例计数守恒）；
 *   C8 n=1 这种配置在配置层与路由层两处都要能挡住（配置校验拒绝、
 *      reconfigure 不生效、路由入口对绕过校验的活动配置二次拒绝）。
 *
 * 另含前端每分片请求计数快照（接口数据）与事故原值回归。
 * 退出码：全部通过 0，任一检查失败 1（供 make run / CI 直接判定）。
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>

#include "shard2.h"

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        g_checks++;                                                            \
        if (!(cond)) {                                                        \
            g_failures++;                                                      \
            printf("  [FAIL] %s:%d: ", __FILE__, __LINE__);                    \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1.0e9 + (double)ts.tv_nsec;
}

/* 确定性 xorshift32，保证测试可复现、无随机数依赖。 */
static uint32_t rnd32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* C0 事故原样回归：旧演示的两个值 + 崩溃值/负值的安全行为。 */
static void check_incident_shape(void) {
    printf("[C0] 事故形态回归\n");
    CHECK(shard_of(17u, 4) == 1, "shard_of(17,4)=%d，旧期望值 1", shard_of(17u, 4));
    CHECK(shard_of(17u, 1) == 0, "事故值 n=1：shard_of(17,1)=%d，期望 0",
          shard_of(17u, 1));
    /* 基线代码在 n=0 时这里会 SIGFPE（exit 136）；修复后必须安全返回。 */
    CHECK(shard_of(17u, 0) == -1, "n=0 应返回 -1 哨兵而不是除零崩溃");
    CHECK(shard_of(17u, -1) == -1, "n=-1 应返回 -1 而不是越界正分片号");
    CHECK(shard_ok(17u, 4) && shard_ok(17u, 1), "合法 n 的 shard_ok 应为真");
    CHECK(!shard_ok(17u, 0) && !shard_ok(17u, -1), "非法 n 的 shard_ok 应为假");
    printf("     shard_of(17,4)=%d shard_of(17,1)=%d shard_of(17,0)=%d "
           "shard_of(17,-1)=%d\n",
           shard_of(17u, 4), shard_of(17u, 1), shard_of(17u, 0),
           shard_of(17u, -1));
}

/* C1+C2：n=1..1024 每一档都路由，且结果恒在 [0,n-1]。 */
static void check_sweep_every_count(void) {
    printf("[C1/C2] 全档扫描 n=1..%d\n", SHARD_CFG_MAX_COUNT);
    long total = 0;
    long violations = 0;
    long n1_zero = 0;
    uint32_t st = 777u;

    for (int n = 1; n <= SHARD_CFG_MAX_COUNT; n++) {
        unsigned keys[12];
        int nk = 0;
        keys[nk++] = 0u;
        keys[nk++] = 1u;
        keys[nk++] = 2u;
        keys[nk++] = (unsigned)n;          /* key == n：取模应回 0 */
        keys[nk++] = (unsigned)(n - 1);    /* 上界内最大键之一 */
        keys[nk++] = (unsigned)n + 1u;     /* key == n+1：取模应回 1 */
        keys[nk++] = 0x9E3779B9u;
        keys[nk++] = 0xFFFFFFFFu;
        for (int j = 0; j < 4; j++) {
            keys[nk++] = (unsigned)rnd32(&st);
        }
        CHECK(nk == 12, "测试键数组容量错误 nk=%d", nk);

        for (int j = 0; j < nk; j++) {
            unsigned k = keys[j];
            int s = shard_of(k, n);
            total++;
            if (s < 0 || s >= n || !shard_ok(k, n)) {
                violations++;
                if (violations <= 10) {
                    printf("  [OOB] n=%d key=%u shard=%d\n", n, k, s);
                }
            }
            if (n == 1 && s == 0) {
                n1_zero++;
            }
        }
    }
    CHECK(violations == 0, "全档扫描 %ld 次路由出现 %ld 次越界", total, violations);
    CHECK(n1_zero == (long)(12), "n=1 档 12 个键应有 12 次落 0，实际 %ld", n1_zero);
    printf("     routes=%ld violations=%ld (n=1 全部落 0：%ld/12 个代表键)\n",
           total, violations, n1_zero);
}

/* C3：n=1 时海量键（含边界值）全部落 0 号分片；数学入口同样成立。 */
static void check_single_shard_all_zero(void) {
    printf("[C3] n=1 全量落 0 号分片\n");
    static const unsigned edge_keys[] = {
        0u, 1u, 2u, 17u, 42u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu
    };
    long bad = 0;
    for (size_t i = 0; i < sizeof(edge_keys) / sizeof(edge_keys[0]); i++) {
        if (shard_of(edge_keys[i], 1) != 0) {
            bad++;
            printf("  [FAIL] 边界键 %u 在 n=1 下落 %d\n", edge_keys[i],
                   shard_of(edge_keys[i], 1));
        }
    }
    const long N = 2000000L;
    uint32_t st = 0xDEADBEEFu;
    double t0 = now_ns();
    for (long i = 0; i < N; i++) {
        unsigned k = (unsigned)rnd32(&st);
        if (shard_of(k, 1) != 0) {
            bad++;
            if (bad <= 5) {
                printf("  [FAIL] 随机键 %u 在 n=1 下落 %d\n", k, shard_of(k, 1));
            }
        }
    }
    double ms = (now_ns() - t0) / 1.0e6;
    int s = -999;
    CHECK(shard_route_checked(0xDEADBEEFu, 1, &s) == SHARD_ROUTE_OK && s == 0,
          "shard_route_checked(n=1) 应成功且 *out=0，rc 路径 s=%d", s);
    CHECK(bad == 0, "n=1 下 %ld+%zu 个键中有 %ld 个未落到 0",
          N, sizeof(edge_keys) / sizeof(edge_keys[0]), bad);
    printf("     %ld 随机键 + %zu 边界键全部 -> shard 0（%.1f ms）\n",
           N, sizeof(edge_keys) / sizeof(edge_keys[0]), ms);
}

/* C4：配置层必须拒绝会让路由越界/除零的一切值，并放行合法档位。 */
static void check_config_rules(void) {
    printf("[C4] 配置层校验（分片表准入）\n");
    const int ok_n[] = {2, 3, 4, 5, 8, 16, 64, 256, 1024};
    for (size_t i = 0; i < sizeof(ok_n) / sizeof(ok_n[0]); i++) {
        CHECK(shard_config_validate(ok_n[i]) == SHARD_CFG_OK,
              "合法分片数 %d 被配置层拒绝：%s", ok_n[i],
              shard_config_strerror(shard_config_validate(ok_n[i])));
    }
    const int single_n[] = {1};
    for (size_t i = 0; i < sizeof(single_n) / sizeof(single_n[0]); i++) {
        int rc = shard_config_validate(single_n[i]);
        CHECK(rc == SHARD_CFG_E_SINGLE,
              "n=1 必须以 SHARD_CFG_E_SINGLE 被配置层拒绝，实际 rc=%d", rc);
    }
    const int nonpos_n[] = {0, -1, -2, -7, -1024, INT_MIN};
    for (size_t i = 0; i < sizeof(nonpos_n) / sizeof(nonpos_n[0]); i++) {
        int rc = shard_config_validate(nonpos_n[i]);
        CHECK(rc == SHARD_CFG_E_NONPOSITIVE,
              "n=%d 应返回 E_NONPOSITIVE，实际 rc=%d", nonpos_n[i], rc);
    }
    const int large_n[] = {1025, 4096, 100000, INT_MAX};
    for (size_t i = 0; i < sizeof(large_n) / sizeof(large_n[0]); i++) {
        int rc = shard_config_validate(large_n[i]);
        CHECK(rc == SHARD_CFG_E_TOO_LARGE,
              "n=%d 应返回 E_TOO_LARGE，实际 rc=%d", large_n[i], rc);
    }
    CHECK(shard_config_check(NULL) == SHARD_CFG_E_NULL, "空配置行应返回 E_NULL");

    /* 分片表行模型：事故值 1 的行不允许通过；合法行通过。 */
    shard_config_t bad_row = {1, 1001u};
    shard_config_t zero_row = {0, 1002u};
    shard_config_t good_row = {4, 1003u};
    CHECK(shard_config_check(&bad_row) == SHARD_CFG_E_SINGLE, "分片表 n=1 行必须被拒");
    CHECK(shard_config_check(&zero_row) == SHARD_CFG_E_NONPOSITIVE, "分片表 n=0 行必须被拒");
    CHECK(shard_config_check(&good_row) == SHARD_CFG_OK, "分片表 n=4 行应通过");
    printf("     拒绝原因示例：%s\n", shard_config_strerror(SHARD_CFG_E_SINGLE));
}

/* C5：单次路由 <= 15ns。严格断言只在 -O2 且无 sanitizer 的构建生效
 * （verify/run.sh 的 build/verify_shard_o2）；插桩/-O0 构建做软兜底。 */
static void check_timing(void) {
    printf("[C5] 路由时延（闸门 15 ns/次）\n");
    enum { ROUNDS = 9, CALLS = 2000000, WARM = 300000 };
    const int ns_to_measure[] = {4, 1024};

    for (size_t ci = 0; ci < sizeof(ns_to_measure) / sizeof(ns_to_measure[0]); ci++) {
        int n = ns_to_measure[ci];
        unsigned sink = 0;
        for (long i = 0; i < WARM; i++) {
            unsigned k = (unsigned)i * 2654435761u + (unsigned)n;
            sink += (unsigned)shard_of(k, n);
        }
        double samples[ROUNDS];
        for (int r = 0; r < ROUNDS; r++) {
            unsigned salt = (unsigned)(r * 1000003 + n);
            double t0 = now_ns();
            for (long i = 0; i < CALLS; i++) {
                unsigned k = (unsigned)i * 2654435761u + salt;
                sink += (unsigned)shard_of(k, n);
            }
            samples[r] = (now_ns() - t0) / (double)CALLS;
        }
        for (int i = 0; i < ROUNDS - 1; i++) {
            for (int j = i + 1; j < ROUNDS; j++) {
                if (samples[j] < samples[i]) {
                    double tmp = samples[i];
                    samples[i] = samples[j];
                    samples[j] = tmp;
                }
            }
        }
        double median = samples[ROUNDS / 2];
        printf("     shard_of n=%4d: 中位 %6.2f ns/次（各轮 ", n, median);
        for (int r = 0; r < ROUNDS; r++) {
            printf("%.2f%s", samples[r], r + 1 == ROUNDS ? ")" : ",");
        }
        printf(" sink=%u\n", sink);

#if defined(__OPTIMIZE__) && !defined(__SANITIZE_ADDRESS__) && \
    !defined(__SANITIZE_THREAD__) && !defined(__SANITIZE_UNDEFINED__)
        CHECK(median <= 15.0,
              "shard_of n=%d 中位 %.2f ns 超过 15ns 硬闸门", n, median);
        printf("     -> -O2 原生构建，15ns 硬闸门：%s\n",
               median <= 15.0 ? "PASS" : "FAIL");
#else
        CHECK(median <= 500.0,
              "调试/插桩构建 shard_of n=%d 中位 %.2fns 异常偏高（软兜底 500ns）",
              n, median);
        printf("     -> 调试/插桩构建，软兜底 500ns：%s（15ns 硬闸门见 verify/run.sh -O2）\n",
               median <= 500.0 ? "PASS" : "FAIL");
#endif
    }
}

/* C6：合法变更经 reconfigure 原子生效，切换后新请求逐键按新路由，
 * 传播耗时远小于 10s SLO；代次单调。 */
static void check_reload_propagation(void) {
    printf("[C6] 改分片数后 10s 内全部按新路由落\n");
    shard_router_t r;
    shard_router_init(&r, 4);
    uint32_t st = 20261209u;

    for (long i = 0; i < 20000; i++) {
        unsigned k = (unsigned)rnd32(&st);
        int s = 0;
        unsigned long long gen = 0;
        CHECK(shard_router_route_ex(&r, k, &s, &gen) == SHARD_ROUTER_OK,
              "旧配置路由失败");
        CHECK(s == shard_of(k, 4) && gen == 1ULL, "旧配置(n=4)路由/代次不一致");
    }

    double t0 = now_ns();
    CHECK(shard_router_reconfigure(&r, 8) == SHARD_CFG_OK, "4 -> 8 重配失败");
    long mismatch = 0;
    for (long i = 0; i < 200000; i++) {
        unsigned k = (unsigned)rnd32(&st);
        int s = 0;
        unsigned long long gen = 0;
        int rc = shard_router_route_ex(&r, k, &s, &gen);
        if (rc != SHARD_ROUTER_OK || gen != 2ULL || s != shard_of(k, 8)) {
            mismatch++;
        }
    }
    CHECK(mismatch == 0, "4->8 切换后 200000 条中有 %ld 条未按新路由", mismatch);

    const int seq[] = {3, 5, 16, 1024, 2};
    unsigned long long expect_gen = 2;
    for (size_t q = 0; q < sizeof(seq) / sizeof(seq[0]); q++) {
        int n = seq[q];
        expect_gen++;
        CHECK(shard_router_reconfigure(&r, n) == SHARD_CFG_OK,
              "重配到 n=%d 失败", n);
        long mm = 0;
        for (long i = 0; i < 20000; i++) {
            unsigned k = (unsigned)rnd32(&st);
            int s = 0;
            unsigned long long gen = 0;
            shard_router_route_ex(&r, k, &s, &gen);
            if (gen != expect_gen || s != shard_of(k, n)) {
                mm++;
            }
        }
        CHECK(mm == 0, "切换到 n=%d（gen=%llu）后有 %ld 条未按新路由",
              n, expect_gen, mm);
    }

    double elapsed_ms = (now_ns() - t0) / 1.0e6;
    printf("     连续 6 次重配 + 46 万条切换后逐键核对，耗时 %.3f ms "
           "（SLO 10000 ms）\n", elapsed_ms);
    CHECK(elapsed_ms <= 10000.0, "配置传播耗时 %.1fms 超过 10s SLO", elapsed_ms);

    unsigned long long sum = 0;
    for (int i = 0; i < SHARD_ROUTER_MAX_SHARDS; i++) {
        sum += shard_router_shard_requests(&r, i);
    }
    unsigned long long total = shard_router_total(&r);
    CHECK(sum == total, "重配后分片计数和 %llu != 总路由 %llu", sum, total);
    shard_router_destroy(&r);
}

/* C7a：连续一千万次混合路由（n 在 1..1024 均匀），零越界。 */
static void check_ten_million_routes(void) {
    printf("[C7] 连续一千万次路由（数学原语，n=1..1024 混合）\n");
    const long TOTAL = 10000000L;
    uint32_t state = 0xABCDEF01u;
    long violations = 0;
    double t0 = now_ns();
    for (long i = 0; i < TOTAL; i++) {
        uint32_t k = rnd32(&state);
        int n = (int)(k % 1024u) + 1; /* 每档 n 都被大量命中 */
        int s = shard_of((unsigned)k, n);
        if (s < 0 || s >= n) {
            violations++;
            if (violations <= 5) {
                printf("  [OOB] i=%ld key=%u n=%d s=%d\n", i, k, n, s);
            }
        }
        if ((i & 0xFFFFFL) == 0 && !shard_ok((unsigned)k, n)) {
            violations++;
        }
    }
    double ms = (now_ns() - t0) / 1.0e6;
    printf("     %ld routes: violations=%ld, %.1f ms, %.2f ns/route\n",
           TOTAL, violations, ms, ms * 1.0e6 / (double)TOTAL);
    CHECK(violations == 0, "一千万次路由出现 %ld 次越界", violations);
}

/* C7b：经服务端路由实例连续一千万次，结果合法且计数守恒。 */
static void check_ten_million_router_routes(void) {
    printf("[C7] 连续一千万次服务端路由实例（n=4，含计数守恒）\n");
    shard_router_t r;
    shard_router_init(&r, 4);
    uint32_t state = 0x55AA55AAu;
    const long TOTAL = 10000000L;
    long bad = 0;
    double t0 = now_ns();
    for (long i = 0; i < TOTAL; i++) {
        unsigned k = (unsigned)rnd32(&state);
        int s = 0;
        unsigned long long gen = 0;
        int rc = shard_router_route_ex(&r, k, &s, &gen);
        if (rc != SHARD_ROUTER_OK || s < 0 || s >= 4 || gen != 1ULL) {
            bad++;
            if (bad <= 5) {
                printf("  [FAIL] i=%ld rc=%d s=%d gen=%llu\n", i, rc, s, gen);
            }
        }
    }
    double ms = (now_ns() - t0) / 1.0e6;
    unsigned long long sum = 0;
    for (int i = 0; i < 4; i++) {
        sum += shard_router_shard_requests(&r, i);
    }
    unsigned long long total = shard_router_total(&r);
    printf("     %ld routes: bad=%ld, %.1f ms; 各分片计数 ", TOTAL, bad, ms);
    for (int i = 0; i < 4; i++) {
        printf("%llu%s", shard_router_shard_requests(&r, i), i + 1 == 4 ? "\n" : "/");
    }
    CHECK(bad == 0, "路由实例一千万次出现 %ld 次异常", bad);
    CHECK(total == (unsigned long long)TOTAL, "routed=%llu，期望 %ld", total, TOTAL);
    CHECK(sum == total, "分片计数和 %llu != routed %llu", sum, total);
    shard_router_destroy(&r);
}

/* C8：n=1 配置在配置层、配置生效入口、路由入口三处都被挡住。 */
static void check_two_layer_block(void) {
    printf("[C8] n=1 配置在配置层与路由层两处都要挡住\n");

    /* 第一层：配置层（分片表写入/变更校验）。C4 已枚举，这里聚焦 n=1。 */
    CHECK(shard_config_validate(1) == SHARD_CFG_E_SINGLE,
          "配置层必须拒绝 n=1（E_SINGLE）");
    shard_config_t row = {1, 7001u};
    CHECK(shard_config_check(&row) == SHARD_CFG_E_SINGLE,
          "分片表中 shard_count=1 的行不得通过配置层");

    shard_router_t r;
    shard_router_init(&r, 4);
    unsigned long long gen_before = r.generation;
    unsigned long long routed_before = shard_router_total(&r);

    /* 第二道边界（生效入口）：reconfigure 走配置层，n=1 被拒且旧配置不动。 */
    int rc1 = shard_router_reconfigure(&r, 1);
    CHECK(rc1 == SHARD_CFG_E_SINGLE, "reconfigure(1) 应返回 E_SINGLE，实际 %d", rc1);
    CHECK(r.count == 4 && r.generation == gen_before,
          "n=1 被拒后活动配置被污染：count=%d gen=%llu", r.count, r.generation);
    CHECK(shard_router_total(&r) == routed_before, "被拒的重配不应改变路由计数");

    const int rejected_n[] = {0, -1, -4, -1024, INT_MIN, 1025, 100000, INT_MAX};
    for (size_t i = 0; i < sizeof(rejected_n) / sizeof(rejected_n[0]); i++) {
        int n = rejected_n[i];
        int expect = (n <= 0) ? SHARD_CFG_E_NONPOSITIVE : SHARD_CFG_E_TOO_LARGE;
        int rc = shard_router_reconfigure(&r, n);
        CHECK(rc == expect, "reconfigure(%d) 应返回 %d，实际 %d", n, expect, rc);
        CHECK(r.count == 4 && r.generation == gen_before,
              "reconfigure(%d) 失败后旧配置被改动", n);
    }

    /* 第三道边界（路由热路径入口，纵深防御）：模拟分片表被直接改写、
     * 或存在绕过配置校验的旧行——活动配置 count 被置为事故值 1。
     * 路由入口必须在取模之前拒绝，不崩溃、不写 out、不计成功。 */
    uint32_t st = 99u;
    const int sentinel = 0x5A5A5A5A;
    r.count = 1;
    unsigned long long rej_before = r.rejected;
    int out_untouched = 1;
    int rc_bad = 0;
    for (int i = 0; i < 1000; i++) {
        unsigned k = (unsigned)rnd32(&st);
        int out = sentinel;
        int rc = shard_router_route(&r, k, &out);
        if (rc != SHARD_ROUTER_E_BADCFG || out != sentinel) {
            out_untouched = 0;
            rc_bad = rc;
        }
    }
    CHECK(out_untouched, "count=1 绕过配置层时路由入口未挡住（rc=%d）或改写了 out",
          rc_bad);
    CHECK(r.rejected - rej_before == 1000ULL,
          "count=1 的 1000 次请求应全部计入 rejected，实际增量 %llu",
          r.rejected - rej_before);
    CHECK(shard_router_total(&r) == routed_before, "被入口拒绝的请求不得计入 routed");

    int out = sentinel;
    r.count = 0;
    CHECK(shard_router_route(&r, 17u, &out) == SHARD_ROUTER_E_BADCFG &&
          out == sentinel, "count=0 时路由入口必须拒绝且不写 out");
    r.count = -7;
    CHECK(shard_router_route(&r, 17u, &out) == SHARD_ROUTER_E_BADCFG &&
          out == sentinel, "count=-7 时路由入口必须拒绝且不写 out");

    /* 恢复合法活动配置后读写路径立即正常。 */
    r.count = 4;
    int s = 0;
    CHECK(shard_router_route(&r, 17u, &s) == SHARD_ROUTER_OK && s == 1,
          "恢复 n=4 后 shard_of(17,4) 应为 1，实际 s=%d", s);
    shard_router_destroy(&r);

    /* 分层语义对照：数学原语/无状态入口对 n=1 仍然完备（C3 的底座），
     * “挡住”的是退化配置进入治理后的服务路径，而不是让取模核心出错。 */
    int s1 = -999;
    CHECK(shard_route_checked(0xDEADBEEFu, 1, &s1) == SHARD_ROUTE_OK && s1 == 0,
          "数学入口 n=1 应成功落 0，实际 s=%d", s1);
    CHECK(shard_route_checked(1u, 0, &s1) == SHARD_ROUTE_E_PARAM,
          "数学入口 n=0 应返回参数错误");
    CHECK(shard_route_checked(1u, 4, NULL) == SHARD_ROUTE_E_PARAM,
          "out=NULL 应返回参数错误");
    printf("     配置层拒绝 n=1；reconfigure 不生效；路由入口对绕过的 n=1 "
           "拒绝 1000 次且零崩溃\n");
}

/* 多线程并发路由 + 运行中重配：验证锁下配置切换线性一致，TSan 干净。 */
static _Atomic int g_thread_stop;

typedef struct {
    shard_router_t *r;
    long long routes;
    long long bad;
    unsigned salt;
} worker_arg_t;

static void *worker_main(void *arg) {
    worker_arg_t *a = (worker_arg_t *)arg;
    long long n = 0;
    long long bad = 0;
    unsigned k = a->salt;
    while (!atomic_load(&g_thread_stop)) {
        k = k * 2654435761u + 1u;
        int s = 0;
        int rc = shard_router_route(a->r, k, &s);
        if (rc != SHARD_ROUTER_OK || s < 0 || s >= SHARD_CFG_MAX_COUNT) {
            bad++;
        }
        n++;
    }
    a->routes = n;
    a->bad = bad;
    return NULL;
}

static void check_threaded_reload(void) {
    printf("[C6/并发] 两线程持续路由 + 主线程连续重配\n");
    shard_router_t r;
    shard_router_init(&r, 4);
    atomic_store(&g_thread_stop, 0);

    pthread_t th[2];
    worker_arg_t args[2];
    args[0].r = &r; args[0].routes = 0; args[0].bad = 0; args[0].salt = 0x11111111u;
    args[1].r = &r; args[1].routes = 0; args[1].bad = 0; args[1].salt = 0x22222222u;
    CHECK(pthread_create(&th[0], NULL, worker_main, &args[0]) == 0, "创建 worker0 失败");
    CHECK(pthread_create(&th[1], NULL, worker_main, &args[1]) == 0, "创建 worker1 失败");

    struct timespec wait30ms = {0, 30L * 1000L * 1000L};
    nanosleep(&wait30ms, NULL);
    CHECK(shard_router_reconfigure(&r, 8) == SHARD_CFG_OK, "并发中 4->8 失败");
    nanosleep(&wait30ms, NULL);
    CHECK(shard_router_reconfigure(&r, 3) == SHARD_CFG_OK, "并发中 8->3 失败");
    nanosleep(&wait30ms, NULL);
    CHECK(shard_router_reconfigure(&r, 4) == SHARD_CFG_OK, "并发中 3->4 失败");
    nanosleep(&wait30ms, NULL);

    atomic_store(&g_thread_stop, 1);
    CHECK(pthread_join(th[0], NULL) == 0, "join worker0 失败");
    CHECK(pthread_join(th[1], NULL) == 0, "join worker1 失败");

    CHECK(args[0].bad == 0 && args[1].bad == 0,
          "并发路由出现异常：worker0 bad=%lld worker1 bad=%lld",
          args[0].bad, args[1].bad);
    unsigned long long sum = 0;
    for (int i = 0; i < SHARD_ROUTER_MAX_SHARDS; i++) {
        sum += shard_router_shard_requests(&r, i);
    }
    unsigned long long total = shard_router_total(&r);
    CHECK(sum == total, "并发后计数不守恒 %llu vs %llu", sum, total);
    CHECK(r.rejected == 0, "合法重配序列下不应有 rejected，实际 %llu", r.rejected);
    printf("     worker 路由数：%lld + %lld = %lld；router.routed=%llu，"
           "计数守恒，rejected=%llu\n",
           args[0].routes, args[1].routes,
           args[0].routes + args[1].routes, total, r.rejected);
    shard_router_destroy(&r);
}

/* 前端按接口展示每个分片接了多少请求：快照与独立参考计数逐片一致。 */
static void check_frontend_shard_counts(void) {
    printf("[前端] 每分片请求计数接口快照\n");
    shard_router_t r;
    shard_router_init(&r, 4);
    uint32_t st = 20261209u;
    const long N = 100000L;
    unsigned long long ref[4] = {0, 0, 0, 0};
    for (long i = 0; i < N; i++) {
        unsigned k = (unsigned)rnd32(&st);
        int s = 0;
        CHECK(shard_router_route(&r, k, &s) == SHARD_ROUTER_OK, "前端计数批次路由失败");
        ref[s]++;
    }

    unsigned long long snap[4];
    int got = shard_router_snapshot(&r, snap, 4);
    CHECK(got == 4, "snapshot 应返回分片数 4，实际 %d", got);
    int ok = 1;
    printf("     GET /api/shards -> {\"shards\":[");
    for (int i = 0; i < 4; i++) {
        if (snap[i] != ref[i] || shard_router_shard_requests(&r, i) != ref[i]) {
            ok = 0;
        }
        printf("%s{\"id\":%d,\"requests\":%llu}", i == 0 ? "" : ",", i, snap[i]);
    }
    printf("]}\n");
    CHECK(ok, "接口每分片计数与路由结果不一致");
    CHECK(snap[0] + snap[1] + snap[2] + snap[3] == (unsigned long long)N,
          "各分片请求数之和应等于总请求 %ld", N);

    /* cap 小于当前分片数时只拷 cap 个并返回真实分片数，不溢出。 */
    unsigned long long small[2];
    int got2 = shard_router_snapshot(&r, small, 2);
    CHECK(got2 == 4 && small[0] == ref[0] && small[1] == ref[1],
          "cap=2 的截断快照异常 got=%d", got2);
    CHECK(shard_router_snapshot(&r, NULL, 4) == SHARD_ROUTER_E_PARAM,
          "snapshot out=NULL 应返回参数错误");
    shard_router_destroy(&r);
}

int main(void) {
    setbuf(stdout, NULL);
    printf("============================================================\n");
    printf(" shard2 分片路由验收：8 条判据 + 分层防御 + 前端计数\n");
    printf("============================================================\n");

    check_incident_shape();
    check_sweep_every_count();
    check_single_shard_all_zero();
    check_config_rules();
    check_timing();
    check_reload_propagation();
    check_ten_million_routes();
    check_ten_million_router_routes();
    check_two_layer_block();
    check_threaded_reload();
    check_frontend_shard_counts();

    printf("------------------------------------------------------------\n");
    if (g_failures == 0) {
        printf("SHARD2 ACCEPT: ALL 8 CRITERIA PASS（checks=%d）\n", g_checks);
        return 0;
    }
    printf("SHARD2 REJECT: %d 项检查失败（checks=%d）\n", g_failures, g_checks);
    return 1;
}
