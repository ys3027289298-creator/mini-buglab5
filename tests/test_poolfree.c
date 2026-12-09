/* poolfree 验收测试：覆盖五条目标。
 * 1) 同一块归还任意次，计数只减一（重复归还幂等）；
 * 2) pfree_count 恒等于实际占用块数；
 * 3) 重复归还后块可再分配，且多线程下同一时刻只发给一个调用方；
 * 4) 单次 take/give 为 O(1) 纳秒级（本文件打印耗时，正式 50ns 门限由基准程序判定）；
 * 5) 连续十万次拿还后计数不为负。
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sched.h>
#include "poolfree.h"

static int g_failures = 0;

#define CHECK(cond, ...) do {                                          \
    if (!(cond)) {                                                     \
        printf("FAIL %s:%d: ", __FILE__, __LINE__);                    \
        printf(__VA_ARGS__);                                           \
        printf("\n");                                                  \
        g_failures++;                                                  \
    }                                                                  \
} while (0)

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

/* 目标 1、2：重复归还幂等，计数始终等于实际占用 */
static void test_duplicate_returns(void) {
    pfree_t p;
    pfree_init(&p);
    CHECK(pfree_count(&p) == 0, "fresh pool count=0 (got %d)", pfree_count(&p));

    /* 从未分配过的块，归还任意次都是空操作 */
    for (int i = 0; i < PB; i++) {
        for (int k = 0; k < 8; k++)
            CHECK(pfree_give(&p, i) == 1, "valid give returns 1 (i=%d)", i);
    }
    CHECK(pfree_count(&p) == 0, "give of never-taken blocks keeps count 0 (got %d)",
          pfree_count(&p));

    /* 越界块号一律拒绝且不影响计数 */
    CHECK(pfree_give(&p, -1) == 0, "give(-1) returns 0");
    CHECK(pfree_give(&p, PB) == 0, "give(PB) returns 0");
    CHECK(pfree_give(&p, 100000) == 0, "give(100000) returns 0");
    CHECK(pfree_count(&p) == 0, "invalid gives keep count 0 (got %d)", pfree_count(&p));

    /* 一次性拿满：必须恰好得到 0..PB-1 各一次 */
    int got[PB];
    int seen[PB];
    memset(seen, 0, sizeof(seen));
    for (int i = 0; i < PB; i++) {
        got[i] = pfree_take(&p);
        CHECK(got[i] >= 0 && got[i] < PB, "take #%d in range (got %d)", i, got[i]);
        if (got[i] >= 0 && got[i] < PB)
            seen[got[i]]++;
    }
    for (int i = 0; i < PB; i++)
        CHECK(seen[i] == 1, "block %d handed out exactly once (seen=%d)", i, seen[i]);
    CHECK(pfree_count(&p) == PB, "full pool count=%d want %d", pfree_count(&p), PB);
    CHECK(pfree_take(&p) == -1, "exhausted pool returns -1");

    /* 逐块：第一次归还是真实迁移（计数 -1），之后重复归还十次不再变化 */
    for (int i = 0; i < PB; i++) {
        int before = pfree_count(&p);
        CHECK(pfree_give(&p, i) == 1, "first give of busy block %d returns 1", i);
        CHECK(pfree_count(&p) == before - 1,
              "first give decrements exactly once (i=%d before=%d after=%d)",
              i, before, pfree_count(&p));
        for (int k = 0; k < 10; k++) {
            CHECK(pfree_give(&p, i) == 1, "duplicate give of valid block returns 1");
            CHECK(pfree_count(&p) == before - 1,
                  "duplicate give must not decrement (i=%d k=%d count=%d)",
                  i, k, pfree_count(&p));
            CHECK(pfree_count(&p) >= 0, "count never negative (i=%d k=%d)", i, k);
        }
    }
    CHECK(pfree_count(&p) == 0, "all returns + duplicates leave count 0 (got %d)",
          pfree_count(&p));

    /* 目标 3 前半：重复归还后的块仍可再次分配，且不重复 */
    int got2[PB];
    int seen2[PB];
    memset(seen2, 0, sizeof(seen2));
    for (int i = 0; i < PB; i++) {
        got2[i] = pfree_take(&p);
        CHECK(got2[i] >= 0 && got2[i] < PB, "re-take #%d in range (got %d)", i, got2[i]);
        if (got2[i] >= 0 && got2[i] < PB)
            seen2[got2[i]]++;
    }
    for (int i = 0; i < PB; i++)
        CHECK(seen2[i] == 1, "re-allocation hands block %d exactly once (seen=%d)",
              i, seen2[i]);
    CHECK(pfree_count(&p) == PB, "re-filled pool count=%d", pfree_count(&p));
    for (int i = 0; i < PB; i++)
        pfree_give(&p, got2[i]);
    CHECK(pfree_count(&p) == 0, "final drain count=0 (got %d)", pfree_count(&p));

    /* 题述最小复现：同一块连还三次，计数不得为负，块可复用且不撞号 */
    pfree_t q;
    pfree_init(&q);
    int a = pfree_take(&q);
    CHECK(a == 0, "first take from fresh pool is block 0 (got %d)", a);
    pfree_give(&q, a);
    pfree_give(&q, a);
    pfree_give(&q, a);
    CHECK(pfree_count(&q) == 0, "triple return leaves count 0 (got %d)", pfree_count(&q));
    int b = pfree_take(&q);
    int c = pfree_take(&q);
    CHECK(b == 0 && c == 1, "reuse after triple return gives b=0 c=1 (b=%d c=%d)", b, c);
    CHECK(pfree_count(&q) == 2, "count after two takes =2 (got %d)", pfree_count(&q));
    pfree_give(&q, b);
    pfree_give(&q, c);
    CHECK(pfree_count(&q) == 0, "cleanup count=0 (got %d)", pfree_count(&q));

    /* 极端重复：同一块还 10000 次 */
    pfree_t z;
    pfree_init(&z);
    int zb = pfree_take(&z);
    for (int k = 0; k < 10000; k++)
        pfree_give(&z, zb);
    CHECK(pfree_count(&z) == 0, "10000x duplicate return count=0 (got %d)",
          pfree_count(&z));
    CHECK(pfree_take(&z) == zb, "block still reusable after 10000 duplicate returns");
    pfree_give(&z, zb);
}

/* 目标 2 + 5：随机混合操作与参考模型逐步核对 */
static void test_random_model(unsigned seed, int steps) {
    pfree_t p;
    pfree_init(&p);
    int busy[PB];
    int model_n = 0;
    memset(busy, 0, sizeof(busy));
    unsigned s = seed;
    for (int step = 0; step < steps; step++) {
        s = s * 1103515245u + 12345u;
        int op = (s >> 16) % 10;
        if (op < 4) { /* 40% 分配 */
            int expect = -1;
            for (int i = 0; i < PB; i++)
                if (!busy[i]) {
                    expect = i;
                    break;
                }
            int got = pfree_take(&p);
            CHECK(got == expect, "model take step=%d got=%d expect=%d", step, got, expect);
            if (expect >= 0) {
                busy[expect] = 1;
                model_n++;
            }
        } else { /* 60% 归还，索引随机（大量命中已空闲块 = 重复归还） */
            s = s * 1103515245u + 12345u;
            int i = (s >> 16) % PB;
            int ret = pfree_give(&p, i);
            CHECK(ret == 1, "valid give always returns 1 (i=%d)", i);
            if (busy[i]) {
                busy[i] = 0;
                model_n--;
            }
        }
        CHECK(pfree_count(&p) == model_n,
              "count matches model at step=%d api=%d model=%d",
              step, pfree_count(&p), model_n);
        CHECK(model_n >= 0 && model_n <= PB, "model count in range (n=%d)", model_n);
    }
    for (int i = 0; i < PB; i++)
        if (busy[i])
            pfree_give(&p, i);
    CHECK(pfree_count(&p) == 0, "model drain count=0 (got %d)", pfree_count(&p));
}

/* 目标 5：连续十万次拿与还，计数不为负（且每轮回到 0） */
static void test_100k_cycles(void) {
    pfree_t p;
    pfree_init(&p);
    int min_count = PB + 1;
    for (int i = 0; i < 100000; i++) {
        int b = pfree_take(&p);
        if (b < 0) {
            printf("FAIL: 100k cycle %d take returned -1\n", i);
            g_failures++;
            break;
        }
        pfree_give(&p, b);
        int c = pfree_count(&p);
        if (c < min_count)
            min_count = c;
        if (c < 0 || c != 0) {
            printf("FAIL: 100k pair cycle %d count=%d (want 0, non-negative)\n", i, c);
            g_failures++;
            break;
        }
    }
    CHECK(pfree_count(&p) == 0, "after 100k take/give cycles count=0 (got %d)",
          pfree_count(&p));
    CHECK(min_count >= 0, "minimum count over 100k cycles was %d (>=0)", min_count);

    /* 十万轮“拿一次 + 连还三次”，重复归还风暴下同样不为负 */
    pfree_init(&p);
    for (int i = 0; i < 100000; i++) {
        int b = pfree_take(&p);
        pfree_give(&p, b);
        pfree_give(&p, b);
        pfree_give(&p, b);
        if (pfree_count(&p) != 0) {
            printf("FAIL: 100k triple-return cycle %d count=%d\n", i, pfree_count(&p));
            g_failures++;
            break;
        }
    }
    CHECK(pfree_count(&p) == 0, "after 100k triple cycles count=0 (got %d)",
          pfree_count(&p));
}

/* 目标 3 后半：多线程并发分配，每个块同一时刻只能被一个调用方持有 */
#define NTHR 16
#define ITERS 20000
static pthread_mutex_t g_holder_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_holders[PB];
static int g_double_handoffs;
static pfree_t g_pool;

static void *worker(void *arg) {
    long tid = (long)(uintptr_t)arg;
    for (int m = 0; m < ITERS; m++) {
        int b;
        for (;;) {
            b = pfree_take(&g_pool);
            if (b >= 0)
                break;
            sched_yield(); /* 池被其他线程拿满时退让重试 */
        }
        /* 测试侧独占检测器：持池位期间登记属主 */
        pthread_mutex_lock(&g_holder_mu);
        if (g_holders[b] != 0) {
            g_double_handoffs++;
            printf("FAIL: block %d handed to two callers (holder=%d, tid=%ld, iter=%d)\n",
                   b, g_holders[b], tid, m);
        }
        g_holders[b] = (int)(tid + 1);
        pthread_mutex_unlock(&g_holder_mu);

        if ((m & 7) == 0)
            sched_yield(); /* 放大竞争窗口 */

        /* 先清测试登记，再归还池位：归还前池位仍置位，他人不可能拿到该块 */
        pthread_mutex_lock(&g_holder_mu);
        g_holders[b] = 0;
        pthread_mutex_unlock(&g_holder_mu);
        pfree_give(&g_pool, b);
    }
    return NULL;
}

static void test_threaded_exclusivity(void) {
    pfree_init(&g_pool);
    memset(g_holders, 0, sizeof(g_holders));
    g_double_handoffs = 0;
    pthread_t th[NTHR];
    for (long t = 0; t < NTHR; t++) {
        int rc = pthread_create(&th[t], NULL, worker, (void *)(uintptr_t)t);
        CHECK(rc == 0, "pthread_create %ld rc=%d", t, rc);
    }
    for (int t = 0; t < NTHR; t++)
        pthread_join(th[t], NULL);
    CHECK(g_double_handoffs == 0, "no double handout under %d threads x %d iters (doubles=%d)",
          NTHR, ITERS, g_double_handoffs);
    CHECK(pfree_count(&g_pool) == 0, "pool drained after threaded stress count=%d",
          pfree_count(&g_pool));
    for (int i = 0; i < PB; i++)
        CHECK(g_holders[i] == 0, "holder marker cleared for block %d", i);
}

/* 目标 4：耗时报告（批量计时，给出 take/give 的平均纳秒数） */
static void test_timing_report(void) {
    pfree_t p;
    pfree_init(&p);
    int h[PB];
    for (int r = 0; r < 2000; r++) {
        for (int i = 0; i < PB; i++)
            h[i] = pfree_take(&p);
        for (int i = 0; i < PB; i++)
            pfree_give(&p, h[i]);
    }
    enum { R = 20000 };
    /* 每轮：分别计时“拿满 PB 块”和“归还这 PB 块”，两段都走正常快路径 */
    double take_sum = 0.0;
    double give_sum = 0.0;
    for (int r = 0; r < R; r++) {
        double t0 = now_ns();
        for (int i = 0; i < PB; i++)
            h[i] = pfree_take(&p);
        double t1 = now_ns();
        take_sum += t1 - t0;

        double g0 = now_ns();
        for (int i = 0; i < PB; i++)
            pfree_give(&p, h[i]);
        double g1 = now_ns();
        give_sum += g1 - g0;
    }
    double take_ns = take_sum / ((double)R * PB);
    double give_ns = give_sum / ((double)R * PB);

    double a = now_ns();
    enum { N = 200000 };
    long sink = 0;
    for (int i = 0; i < N; i++) {
        int b = pfree_take(&p);
        if (b < 0) {
            printf("FAIL: timing pair cycle %d take returned -1\n", i);
            g_failures++;
            break;
        }
        pfree_give(&p, b);
        sink += b;
    }
    double z = now_ns();
    CHECK(pfree_count(&p) == 0, "timing section leaves pool drained (count=%d)",
          pfree_count(&p));
    printf("poolfree timing: take=%.2f ns/op  give=%.2f ns/op  pair=%.2f ns/cycle "
           "(sink=%ld, count=%d, 50ns gate: %s)\n",
           take_ns, give_ns, (z - a) / N, sink, pfree_count(&p),
           (take_ns < 50.0 && give_ns < 50.0) ? "PASS" : "MISS");
    /* 宽松的防回归门槛；严格 50ns 门限以专用基准在目标优化构建下的判定为准 */
    CHECK(take_ns < 250.0, "take average %.2f ns below loose 250ns guard", take_ns);
    CHECK(give_ns < 250.0, "give average %.2f ns below loose 250ns guard", give_ns);
}

/* 保留原演示程序的操作序列与输出格式，便于简单的输出核对 */
static void demo_original_sequence(void) {
    pfree_t p;
    pfree_init(&p);
    int a = pfree_take(&p);
    pfree_give(&p, a);
    pfree_give(&p, a); /* 重复归还 */
    printf("poolfree: count=%d (expect 0)\n", pfree_count(&p));
    int b = pfree_take(&p);
    int c = pfree_take(&p);
    printf("poolfree: b=%d c=%d count=%d\n", b, c, pfree_count(&p));
    pfree_give(&p, b);
    pfree_give(&p, c);
}

int main(void) {
    setbuf(stdout, NULL);
    demo_original_sequence();
    printf("== poolfree acceptance ==\n");
    test_duplicate_returns();
    test_random_model(20261209u, 200000);
    test_100k_cycles();
    test_threaded_exclusivity();
    test_timing_report();
    if (g_failures == 0) {
        printf("poolfree: ALL CHECKS PASSED (PB=%d)\n", PB);
        return 0;
    }
    printf("poolfree: %d CHECK(S) FAILED\n", g_failures);
    return 1;
}
