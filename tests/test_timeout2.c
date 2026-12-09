/*
 * timeout2 验收测试：时间预算扣减。
 *
 * 起因：一笔 100ms 预算的请求，逐次扣 60ms，旧实现“先扣再判”，
 * 超额扣减时 spent 被推过 budget，to_left 变成负数（100 - 180 = -80ms）；
 * 上层把负数当溢出，把已经干完的请求整笔判成超时。
 *
 * 八条目标（全部成立才算过）：
 *   门1 扣减之后超过预算必须返回失败；
 *   门2 预算在任何时刻不变成负数；
 *   门3 100ms 预算、三次各 60ms，第三次必须失败；
 *   门4 剩余时间在任何时刻可读且不为负；
 *   门5 一次扣减不超过 8ns（-O2 无 sanitizer 构建严格断言；
 *       -O0 / 消毒构建有插桩，只做合理性兜底）；
 *   门6 一笔请求里扣 1000 次之后，预算与剩余时间相符；
 *   门7 预算从 1ms 到 60000ms，每一档都满足门 1–6；
 *   门8 扣减次数从 1 次到 10000 次，每一档都满足门 1–4。
 *
 * 扣减语义固定为“先判后扣”：cost >= 0 且 cost <= 剩余时间才成功并累加，
 * 否则整笔拒绝、状态不变。因此预算与剩余时间永远不可能为负，
 * 且剩余时间恒等于 budget - spent。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <limits.h>
#include "timeout2.h"

static int g_failures = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("  [FAIL] line %d: ", __LINE__);                            \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

static volatile long g_sink;

/* 期望的扣减结果：非负且不超过剩余时间才允许成功。 */
static int expect_ok(long left, long cost) {
    return cost >= 0 && cost <= left;
}

/* 门2/门4：预算与剩余时间在任意时刻都必须非负、且二者相符。 */
static void check_invariants(const to_t *t, const char *where) {
    long left = to_left(t);
    CHECK(t->budget >= 0, "%s: budget=%ld 为负", where, t->budget);
    CHECK(t->spent >= 0, "%s: spent=%ld 为负", where, t->spent);
    CHECK(t->spent <= t->budget, "%s: spent=%ld 超过 budget=%ld",
          where, t->spent, t->budget);
    CHECK(left >= 0, "%s: left=%ld 为负", where, left);
    CHECK(left == t->budget - t->spent,
          "%s: left=%ld 与 budget-spent=%ld 不符",
          where, left, t->budget - t->spent);
}

/* 执行一次扣减并按固定语义逐项断言；返回实际结果。 */
static int charge_checked(to_t *t, long cost, const char *where) {
    long before_left = to_left(t);
    long before_spent = t->spent;
    int want = expect_ok(before_left, cost);
    int got = to_charge(t, cost);

    CHECK(got == want, "%s: cost=%ld left=%ld 期望 %d 实际 %d",
          where, cost, before_left, want, got);
    if (got) {
        CHECK(t->spent == before_spent + cost,
              "%s: 成功扣减后 spent 应为 %ld 实际 %ld",
              where, before_spent + cost, t->spent);
        CHECK(to_left(t) == before_left - cost,
              "%s: 成功扣减后 left 应为 %ld 实际 %ld",
              where, before_left - cost, to_left(t));
    } else {
        CHECK(t->spent == before_spent, "%s: 失败扣减改动了 spent", where);
        CHECK(to_left(t) == before_left, "%s: 失败扣减改动了 left", where);
    }
    check_invariants(t, where);
    return got;
}

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

/* 用一次外部调用扣减 cost，返回本批的单次耗时（ns/call）。 */
static double bench_batch(long budget, long cost, int calls) {
    to_t t;
    to_init(&t, budget);
    double a = now_ns();
    for (int i = 0; i < calls; i++) g_sink += to_charge(&t, cost);
    double b = now_ns();
    return (b - a) / (double)calls;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* 多次取样取中位数，抵抗调度抖动；同时返回最小值供参考。 */
static double bench_median(long budget, long cost, int calls,
                           int rounds, double *out_min) {
    double samples[64];
    if (rounds > 64) rounds = 64;
    for (int r = 0; r < rounds; r++) samples[r] = bench_batch(budget, cost, calls);
    qsort(samples, (size_t)rounds, sizeof(double), cmp_double);
    if (out_min) *out_min = samples[0];
    return samples[rounds / 2];
}

/*
 * 门5：单次扣减 <= 8ns。
 * -O2 且未开 sanitizer 时严格断言；-O0 / ASan / UBSan 有函数插桩与
 * 未优化调用，8ns 的权威数据以 -O2 构建为准，这里只做软兜底，
 * 防止耗时出现数量级异常。
 */
static void check_timing_gate(long budget, const char *tag, int calls, int rounds) {
    double min_ns = 0.0;
    double med = bench_median(budget, 0, calls, rounds, &min_ns);
#if defined(__OPTIMIZE__) && !defined(__SANITIZE_ADDRESS__) && \
    !defined(__SANITIZE_THREAD__) && !defined(__SANITIZE_UNDEFINED__)
    CHECK(med <= 8.0, "%s: 单次扣减中位 %.2fns 超过 8ns", tag, med);
    printf("    %s: 单次扣减中位 %.2fns 最小 %.2fns（闸门 8ns）\n",
           tag, med, min_ns);
#else
    CHECK(med <= 500.0, "%s: 调试/插桩构建单次扣减 %.2fns 异常偏高", tag, med);
    printf("    %s: 单次扣减中位 %.2fns（-O0/消毒构建，8ns 闸门见 -O2）\n",
           tag, med);
#endif
}

/* ---- 门3：题述故障场景 ---- */
static void test_incident(void) {
    printf("== 门3: 100ms 预算、三次各 60ms，第三次必须失败\n");
    to_t t;
    to_init(&t, 100);

    int r1 = charge_checked(&t, 60, "incident#1");
    CHECK(r1 == 1, "第一次 60ms 应成功");
    CHECK(to_left(&t) == 40, "第一次后剩余应为 40ms，实际 %ld", to_left(&t));

    int r2 = charge_checked(&t, 60, "incident#2");
    CHECK(r2 == 0, "第二次 60ms 已超过剩余 40ms，必须失败");

    int r3 = charge_checked(&t, 60, "incident#3");
    CHECK(r3 == 0, "第三次必须失败");
    CHECK(to_left(&t) == 40, "三次之后剩余必须仍为 40ms，实际 %ld",
          to_left(&t));
    CHECK(t.spent == 60, "失败的两笔不得扣入 spent，实际 spent=%ld", t.spent);
    printf("    charge 60/60/60 -> %d/%d/%d left=%ld spent=%ld\n",
           r1, r2, r3, to_left(&t), t.spent);
}

/* ---- 门1：超额扣减返回失败；门2/4：任何时刻不负 ---- */
static void test_overdraft_and_signs(void) {
    printf("== 门1/2/4: 超额扣减必须失败，预算与剩余时间不得为负\n");
    long costs[] = {1, 11, 10, 1, LONG_MAX, 0, 9, -1, -LONG_MAX, 5, 4, 3, 2, 1};
    size_t n = sizeof(costs) / sizeof(costs[0]);

    to_t t;
    to_init(&t, 10);
    check_invariants(&t, "init(10)");
    for (size_t i = 0; i < n; i++) {
        char where[64];
        snprintf(where, sizeof where, "overdraft#%zu cost=%ld", i, costs[i]);
        charge_checked(&t, costs[i], where);
    }

    /* 预算为 0：扣 0 可以成功，扣任何正数都必须失败。 */
    to_t z;
    to_init(&z, 0);
    check_invariants(&z, "init(0)");
    CHECK(charge_checked(&z, 0, "zero#0") == 1, "零预算扣零应成功");
    CHECK(charge_checked(&z, 1, "zero#1") == 0, "零预算扣一必须失败");
    CHECK(to_left(&z) == 0, "零预算剩余必须为 0");

    /* 负预算：初始化后按 0 处理，剩余时间不得为负。 */
    to_t neg;
    to_init(&neg, -7);
    CHECK(neg.budget == 0, "负预算初始化后应为 0，实际 %ld", neg.budget);
    check_invariants(&neg, "init(-7)");
    CHECK(charge_checked(&neg, 1, "neg#1") == 0, "负预算扣一必须失败");

    /* 预算取 LONG_MAX 也不会因 spent+cost 溢出：先扣满，再扣一必须失败。 */
    to_t big;
    to_init(&big, LONG_MAX);
    CHECK(charge_checked(&big, LONG_MAX, "big#1") == 1, "扣满 LONG_MAX 应成功");
    CHECK(to_left(&big) == 0, "扣满后剩余应为 0");
    CHECK(charge_checked(&big, 1, "big#2") == 0, "扣满后再扣必须失败");
}

/* ---- 门6：一笔请求扣 1000 次后预算与剩余时间相符 ---- */
static void test_thousand_charges(void) {
    printf("== 门6: 扣 1000 次后预算与剩余时间相符\n");
    long budget = 100000, cost = 100, sum = 0;
    to_t t;
    to_init(&t, budget);
    for (int i = 0; i < 1000; i++) {
        char where[64];
        snprintf(where, sizeof where, "thousand#%d", i);
        int ok = charge_checked(&t, cost, where);
        CHECK(ok == 1, "第 %d 次扣减应成功（剩余 %ld）", i, to_left(&t));
        if (ok) sum += cost;
    }
    CHECK(t.spent == sum, "spent=%ld 与成功扣减之和 %ld 不符", t.spent, sum);
    CHECK(t.budget == budget, "budget 应由 %ld 保持为 %ld，实际 %ld",
          budget, budget, t.budget);
    CHECK(to_left(&t) == budget - sum, "left=%ld 应为 budget-spent=%ld",
          to_left(&t), budget - sum);
    CHECK(to_left(&t) == 0, "1000×100 恰好用完 100000，剩余应为 0，实际 %ld",
          to_left(&t));
    CHECK(to_charge(&t, 1) == 0, "用完之后再扣必须失败");
    printf("    1000 次 × 100ms：spent=%ld left=%ld budget=%ld\n",
           t.spent, to_left(&t), t.budget);
}

/* ---- 门7：预算 1ms..60000ms 每档满足门1-6 ---- */
static void test_budget_tiers(void) {
    printf("== 门7: 预算 1..60000ms 每档满足门 1-6\n");
    static const long budgets[] = {
        1, 2, 5, 10, 20, 50, 100, 200, 500, 1000,
        2000, 5000, 10000, 30000, 60000
    };
    for (size_t bi = 0; bi < sizeof(budgets) / sizeof(budgets[0]); bi++) {
        long budget = budgets[bi];
        to_t t;
        to_init(&t, budget);
        check_invariants(&t, "tier init");

        /* 门1：超过预算的扣减必须失败，且不改变状态。 */
        CHECK(charge_checked(&t, budget, "tier full") == 1,
              "预算 %ld 扣满应成功", budget);
        CHECK(to_left(&t) == 0, "预算 %ld 扣满后剩余应为 0", budget);
        CHECK(charge_checked(&t, 1, "tier over") == 0,
              "预算 %ld 扣满后再扣必须失败", budget);

        /* 门3 的模式在每个档位都验证一次：两笔恰好用满预算，第三笔必超。
         * 两个半额之和恰为 budget（奇数预算时拆成 ceil/floor），
         * 用满后剩余为 0 而不是负数，再扣 1ms 必须失败。 */
        to_t s;
        to_init(&s, budget);
        long c1 = budget - budget / 2;   /* ceil(budget/2) */
        long c2 = budget / 2;            /* floor(budget/2) */
        int s1 = charge_checked(&s, c1, "tier incident#1");
        int s2 = charge_checked(&s, c2, "tier incident#2");
        int s3 = charge_checked(&s, 1, "tier incident#3");
        CHECK(s1 == 1 && s2 == 1,
              "预算 %ld 下两笔 %ld+%ldms 应成功，实际 %d/%d",
              budget, c1, c2, s1, s2);
        CHECK(s3 == 0, "预算 %ld 用满后第三笔必须失败", budget);
        CHECK(to_left(&s) == 0, "预算 %ld 用满后剩余应为 0，实际 %ld",
              budget, to_left(&s));
        CHECK(s.spent == budget, "预算 %ld 用满后 spent 应等于 budget，实际 %ld",
              budget, s.spent);

        /* 门6：每档都做一次 1000 次扣减后的账实相符检查。
         * 预算 >= 1000 时每档扣 1ms；小于 1ms 的档位扣 0，末尾再扣剩余。 */
        to_t q;
        to_init(&q, budget);
        long sum = 0;
        long step = budget >= 1000 ? 1 : 0;
        for (int i = 0; i < 999; i++) {
            int ok = charge_checked(&q, step, "tier 1000");
            CHECK(ok == 1, "预算 %ld 第 %d 次小扣减应成功", budget, i);
            if (ok) sum += step;
        }
        long rest = budget - sum;
        CHECK(charge_checked(&q, rest, "tier rest") == 1,
              "预算 %ld 第 1000 次扣剩余 %ld 应成功", budget, rest);
        sum += rest;
        CHECK(q.spent == sum, "预算 %ld spent=%ld 与累计 %ld 不符",
              budget, q.spent, sum);
        CHECK(to_left(&q) == 0, "预算 %ld 一千次后剩余应为 0，实际 %ld",
              budget, to_left(&q));
        CHECK(to_left(&q) == q.budget - q.spent,
              "预算 %ld 一千次后剩余与 budget-spent 不符", budget);

        /* 门5：每档都测一次单次扣减耗时（成本 0，不消耗预算）。 */
        char tag[64];
        snprintf(tag, sizeof tag, "budget=%ldms", budget);
        check_timing_gate(budget, tag, 20000, 5);
    }
}

/* ---- 门8：扣减次数 1..10000 每档满足门1-4 ---- */
static void test_count_tiers(void) {
    printf("== 门8: 扣减次数 1..10000 每档满足门 1-4\n");
    static const int counts[] = {
        1, 2, 3, 4, 5, 10, 20, 50, 100, 500,
        1000, 2000, 5000, 10000
    };
    for (size_t ci = 0; ci < sizeof(counts) / sizeof(counts[0]); ci++) {
        int n = counts[ci];

        /* 门3 题述场景：次数 >= 3 时必须看到第三次失败。 */
        to_t s;
        to_init(&s, 100);
        int r[3] = {0, 0, 0};
        for (int i = 0; i < n && i < 3; i++) {
            r[i] = charge_checked(&s, 60, "count incident");
        }
        if (n >= 1) CHECK(r[0] == 1, "次数 %d 下第一笔 60ms 应成功", n);
        if (n >= 2) CHECK(r[1] == 0, "次数 %d 下第二笔 60ms 应失败", n);
        if (n >= 3) CHECK(r[2] == 0, "次数 %d 下第三次必须失败", n);
        CHECK(to_left(&s) == 40, "次数 %d 下剩余应保持 40", n);

        /* 门1/2/4：按次数执行一串扣减，每次结果与语义一致，
         * 过程中预算与剩余时间始终非负且相符。 */
        to_t t;
        to_init(&t, 1000);
        for (int i = 0; i < n; i++) {
            long cost = (long)((i * 7 + 3) % 17);  /* 0..16 交替出现 */
            charge_checked(&t, cost, "count sequence");
        }
        /* 显式超额一笔：必须失败且状态不变。 */
        long left = to_left(&t);
        CHECK(charge_checked(&t, left + 1, "count overdraft") == 0,
              "次数 %d 下超出剩余 1ms 的扣减必须失败", n);
        CHECK(to_left(&t) == left, "次数 %d 下失败扣减不得改变剩余", n);
        CHECK(to_left(&t) == t.budget - t.spent,
              "次数 %d 后剩余与 budget-spent 不符", n);
    }
}

/* 门5 的权威测量：大样本、多轮中位数。 */
static void test_timing(void) {
    printf("== 门5: 一次扣减不超过 8ns\n");
    double min_ns = 0.0;
    double med = bench_median(1000000000L, 1, 200000, 9, &min_ns);
#if defined(__OPTIMIZE__) && !defined(__SANITIZE_ADDRESS__) && \
    !defined(__SANITIZE_THREAD__) && !defined(__SANITIZE_UNDEFINED__)
    CHECK(med <= 8.0, "单次扣减中位 %.2fns 超过 8ns", med);
    printf("    -O2 基准：中位 %.2fns 最小 %.2fns（闸门 8ns）\n", med, min_ns);
#else
    CHECK(med <= 500.0, "调试/插桩构建单次扣减 %.2fns 异常偏高", med);
    printf("    调试/插桩构建：中位 %.2fns（8ns 闸门以 -O2 构建为准）\n", med);
#endif
}

int main(int argc, char **argv) {
    setbuf(stdout, NULL);

    /* 保留最初的演示输出，便于直接看修复前后差异。 */
    to_t demo;
    to_init(&demo, 100);
    int d1 = to_charge(&demo, 60);
    long l1 = to_left(&demo);
    printf("timeout2: charge 60 -> %d left=%ld\n", d1, l1);
    int d2 = to_charge(&demo, 60);
    long l2 = to_left(&demo);
    printf("timeout2: charge 60 -> %d left=%ld (should fail)\n", d2, l2);

    if (argc > 1 && strcmp(argv[1], "perf") == 0) {
        test_timing();
    } else {
        test_incident();
        test_overdraft_and_signs();
        test_thousand_charges();
        test_budget_tiers();
        test_count_tiers();
        test_timing();
    }

    if (g_failures == 0) {
        printf("timeout2 accept: 八条目标同时成立, verdict=PASS\n");
        return 0;
    }
    printf("timeout2 accept: %d 项检查失败, verdict=FAIL\n", g_failures);
    return 1;
}
