/*
 * deque2 自带驱动：
 *   1) 保留最初的演示序列与输出；
 *   2) 追加五条目标的确定性回归：
 *      门1 前推后前弹，值必须等于刚推入的那个（含题述 3x3 序列）；
 *      门2 两端各自推入/弹出，逻辑顺序互不干扰；
 *      门3 满队列推入返回失败且不覆盖已有元素；
 *      门4 前端 push / pop 单次耗时 <= 30 ns（批量计时；消毒构建下只测不判）；
 *      门5 连续一万次两端交替推进弹出，不丢不重不错序。
 */
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include "deque2.h"

static int g_failures = 0;

#define CHECK(cond, msg) do {                                          \
    if (!(cond)) {                                                     \
        printf("deque2 CHECK FAIL line %d: %s\n", __LINE__, msg);     \
        g_failures++;                                                  \
    }                                                                  \
} while (0)

static volatile int g_sink;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- 门4 计时：rdtsc 逐次 bracket 目标操作本身，把状态还原操作放在
 *      计时区间之外；周期数按实测 TSC 频率换算为 ns。 ---- */

static uint64_t rdtsc_now(void) {
    unsigned lo, hi;
    __asm__ __volatile__("lfence; rdtsc" : "=a"(lo), "=d"(hi) : : "memory");
    return ((uint64_t)hi << 32) | (uint64_t)lo;
}

/* 实测 TSC 周期 / 纳秒 */
static double cycles_per_ns(void) {
    uint64_t t0 = now_ns(), c0 = rdtsc_now();
    struct timespec z = {0, 100 * 1000 * 1000};
    nanosleep(&z, NULL);
    uint64_t t1 = now_ns(), c1 = rdtsc_now();
    return (double)(c1 - c0) / (double)(t1 - t0);
}

/* 打满 7/8 槽，逐次前推（仅计时 push_front），区间外前弹还原 */
static double bench_push_front(int n, double cpn) {
    dq_t q; dq_init(&q);
    for (int i = 0; i < DQ - 1; i++) dq_push_back(&q, i);
    for (int i = 0; i < 1000; i++) {
        int v; dq_push_front(&q, i); dq_pop_front(&q, &v); g_sink += v;
    }
    uint64_t cycles = 0;
    for (int i = 0; i < n; i++) {
        uint64_t a = rdtsc_now();
        int rc = dq_push_front(&q, i);
        uint64_t b = rdtsc_now();
        cycles += b - a;
        int v; dq_pop_front(&q, &v);       /* 区间外还原 */
        g_sink += rc + v;
    }
    return (double)cycles / (double)n / cpn;
}

/* 打满 8 槽，逐次前弹（仅计时 pop_front），区间外后推还原 */
static double bench_pop_front(int n, double cpn) {
    dq_t q; dq_init(&q);
    for (int i = 0; i < DQ; i++) dq_push_back(&q, i);
    for (int i = 0; i < 1000; i++) {
        int v; dq_pop_front(&q, &v); dq_push_back(&q, v); g_sink += v;
    }
    uint64_t cycles = 0;
    for (int i = 0; i < n; i++) {
        int v = -1;
        uint64_t a = rdtsc_now();
        int rc = dq_pop_front(&q, &v);
        uint64_t b = rdtsc_now();
        cycles += b - a;
        dq_push_back(&q, i);               /* 区间外还原 */
        g_sink += rc + v;
    }
    return (double)cycles / (double)n / cpn;
}

int main(void) {
    dq_t q;
    dq_init(&q);
    int v;

    /* ---- 原始演示序列（输出保持不变） ---- */
    dq_push_back(&q, 1);
    dq_push_back(&q, 2);
    dq_push_front(&q, 0);
    printf("deque2: pop_front=%d", dq_pop_front(&q, &v)); printf(" v=%d\n", v);
    printf("deque2: pop_front=%d", dq_pop_front(&q, &v)); printf(" v=%d (expect 1)\n", v);

    /* ---- 门1：前推一个、前弹一个，值必须严格相等（含负值/边界） ---- */
    {
        int probes[] = {0, 1, -1, 101, 202, 303, -123456789};
        for (unsigned i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
            dq_t t; dq_init(&t);
            int x = probes[i], out = 0x55;
            CHECK(dq_push_front(&t, x) == 1, "push_front should succeed on empty");
            CHECK(dq_pop_front(&t, &out) == 1, "pop_front should succeed");
            CHECK(out == x, "front push/pop must return the same value");
        }
    }

    /* ---- 门1 题述压测：前端推入 3 个 {101,202,303}，前端弹出 3 个，
     *      期望顺序 303,202,101（每次前推的元素在最前） ---- */
    {
        dq_t t; dq_init(&t);
        const int pushed[3] = {101, 202, 303};
        const int expect[3] = {303, 202, 101};
        for (int i = 0; i < 3; i++)
            CHECK(dq_push_front(&t, pushed[i]) == 1, "3x3 push");
        for (int i = 0; i < 3; i++) {
            int out = -1;
            CHECK(dq_pop_front(&t, &out) == 1, "3x3 pop rc");
            CHECK(out == expect[i], "3x3 pop value/order");
        }
        CHECK(dq_pop_front(&t, &v) == 0, "3x3 queue must be empty");
    }

    /* ---- 门1 负下标专项：连续前推 1000 次（lo 穿越数百个取模周期），
     *      逐次前弹，值必须原样回读 ---- */
    {
        dq_t t; dq_init(&t);
        for (int i = 0; i < 1000; i++) {
            CHECK(dq_push_front(&t, i) == 1, "drift push_front rc");
            int out = -1;
            CHECK(dq_pop_front(&t, &out) == 1 && out == i,
                  "drift front round-trip after lo went negative");
        }
        CHECK(t.lo == t.hi, "drift queue empty at end");
    }

    /* ---- 门2：两端交错的固定序列，逻辑顺序必须与手工推导一致 ---- */
    {
        dq_t t; dq_init(&t);
        int out;
        for (int i = 1; i <= 4; i++) CHECK(dq_push_back(&t, i) == 1, "mixed back fill");
        /* 前推顺序 40,30,20,10 -> 最终 front->back: 10,20,30,40,1,2,3,4 */
        CHECK(dq_push_front(&t, 40) == 1, "front 40");
        CHECK(dq_push_front(&t, 30) == 1, "front 30");
        CHECK(dq_push_front(&t, 20) == 1, "front 20");
        CHECK(dq_push_front(&t, 10) == 1, "front 10");
        const int want[DQ] = {10, 20, 30, 40, 1, 2, 3, 4};
        CHECK(dq_push_back(&t, 99) == 0, "full push_back must fail");
        CHECK(dq_push_front(&t, 99) == 0, "full push_front must fail");
        for (int i = 0; i < DQ; i++) {
            CHECK(dq_pop_front(&t, &out) == 1, "mixed pop rc");
            CHECK(out == want[i], "mixed order");
        }
        CHECK(dq_pop_front(&t, &out) == 0, "empty pop_front must fail");
        CHECK(dq_pop_back(&t, &out) == 0, "empty pop_back must fail");
    }

    /* ---- 门2：各自一端推入、各自一端弹出，互不干扰。
     *      前端推入 1,2,3（最终 3,2,1），后端推入 7,8,9（最终 7,8,9）；
     *      前弹得到 3,2,1，后弹得到 9,8,7，且两端不串值。 ---- */
    {
        dq_t t; dq_init(&t);
        int out;
        for (int i = 1; i <= 3; i++) CHECK(dq_push_front(&t, i) == 1, "end-B front push");
        for (int i = 7; i <= 9; i++) CHECK(dq_push_back(&t, i) == 1, "end-B back push");
        int want_front[3] = {3, 2, 1};
        int want_back[3] = {9, 8, 7};
        for (int i = 0; i < 3; i++) {
            CHECK(dq_pop_front(&t, &out) == 1 && out == want_front[i],
                  "front end order");
            CHECK(dq_pop_back(&t, &out) == 1 && out == want_back[i],
                  "back end order");
        }
        CHECK(t.lo == t.hi, "both ends drained empty");
    }

    /* ---- 门3：后端填满 8 个后第 9 次推入失败且不覆盖；排空值正确 ---- */
    {
        dq_t t; dq_init(&t);
        for (int i = 0; i < DQ; i++)
            CHECK(dq_push_back(&t, 100 + i) == 1, "fill DQ");
        int snap[DQ];
        for (int i = 0; i < DQ; i++) snap[i] = t.v[i];
        int lo = t.lo, hi = t.hi;
        CHECK(dq_push_back(&t, 999) == 0, "9th back push rejected");
        CHECK(dq_push_front(&t, 998) == 0, "9th front push rejected");
        CHECK(t.lo == lo && t.hi == hi, "rejected push must not move coords");
        for (int i = 0; i < DQ; i++)
            CHECK(t.v[i] == snap[i], "rejected push must not overwrite slots");
        int out;
        for (int i = 0; i < DQ; i++) {
            CHECK(dq_pop_front(&t, &out) == 1 && out == 100 + i, "full drain order");
        }
    }

    /* ---- 门3：前端填满后两端推入同样失败，排空顺序正确 ---- */
    {
        dq_t t; dq_init(&t);
        for (int i = 0; i < DQ; i++)
            CHECK(dq_push_front(&t, 200 + i) == 1, "front fill DQ");
        CHECK(dq_push_front(&t, 1) == 0 && dq_push_back(&t, 1) == 0,
              "front-full rejects both ends");
        int out;
        /* 前推顺序 200..207：最前是 207，最后（后端）是 200 */
        for (int i = 0; i < DQ; i++) {
            CHECK(dq_pop_back(&t, &out) == 1 && out == 200 + i,
                  "front-fill back-drain order");
        }
    }

    /* ---- 门4：前端 push / pop 单次耗时 <= 30 ns（rdtsc 逐次计时）。 ---- */
    {
        const int n = 30000;
        double cpn = cycles_per_ns();
        (void)bench_push_front(2000, cpn);   /* 预热 */
        (void)bench_pop_front(2000, cpn);
        double push_ns = bench_push_front(n, cpn);
        double pop_ns  = bench_pop_front(n, cpn);
        printf("deque2: front push=%.2fns pop=%.2fns (limit 30)\n", push_ns, pop_ns);
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define DQ_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define DQ_SANITIZED 1
#endif
#endif
#ifndef DQ_SANITIZED
        CHECK(push_ns <= 30.0, "front push latency exceeds 30 ns");
        CHECK(pop_ns <= 30.0, "front pop latency exceeds 30 ns");
#else
        (void)push_ns; (void)pop_ns; /* 消毒构建开销大，只测不判；计时门见 -O2 构建 */
#endif
    }

    /* ---- 门5：连续一万次两端交替推进弹出，每个唯一值原样返回；
     *      前推+后弹 / 后推+前弹 的跨端组合会让逻辑坐标持续穿越
     *      取模边界，任何负下标错误都会在这里读错或越界 ---- */
    {
        dq_t t; dq_init(&t);
        for (int i = 1; i <= 10000; i++) {
            int x = i;
            int push_front = (i & 1);          /* 奇偶交替选择推入端 */
            int pop_front  = (i & 2);          /* 独立交替选择弹出端 */
            CHECK(push_front ? dq_push_front(&t, x) == 1
                             : dq_push_back(&t, x) == 1, "10k push rc");
            int out = -1;
            CHECK(pop_front ? dq_pop_front(&t, &out) == 1
                            : dq_pop_back(&t, &out) == 1, "10k pop rc");
            CHECK(out == x, "10k value round-trip (no loss/dup/swap)");
        }
        CHECK(t.lo == t.hi, "10k alternating session ends empty");
    }

    /* ---- 门5：滑动窗口，前端填满 8 个后持续 后弹+前推，
     *      再换成后端填满后持续 前弹+后推；lo/hi 连续穿越负数与多个
     *      取模周期，每个弹出的都是最老的那个，不丢不重不错序 ---- */
    {
        dq_t t; dq_init(&t);
        int out;
        for (int i = 0; i < DQ; i++) CHECK(dq_push_front(&t, i) == 1, "window front fill");
        for (int i = DQ; i < 40000; i++) {
            CHECK(dq_pop_back(&t, &out) == 1 && out == i - DQ,
                  "window back-drain oldest value (no loss/dup/order)");
            CHECK(dq_push_front(&t, i) == 1, "window push_front after back-drain");
        }

        dq_init(&t);
        for (int i = 0; i < DQ; i++) CHECK(dq_push_back(&t, i) == 1, "window back fill");
        for (int i = DQ; i < 40000; i++) {
            CHECK(dq_pop_front(&t, &out) == 1 && out == i - DQ,
                  "window front-drain oldest value (no loss/dup/order)");
            CHECK(dq_push_back(&t, i) == 1, "window push_back after front-drain");
        }
        /* 循环结束时窗口里仍是最后 8 个；按序排空验证一致性 */
        CHECK(t.hi - t.lo == DQ, "window holds DQ elements before final drain");
        for (int i = 40000 - DQ; i < 40000; i++)
            CHECK(dq_pop_front(&t, &out) == 1 && out == i, "window final drain order");
        CHECK(t.lo == t.hi, "window queue ends empty");
    }

    if (g_failures == 0) {
        printf("deque2: regression ALL PASS (incl. 10000 alternating ops)\n");
        return 0;
    }
    printf("deque2: regression FAILURES=%d\n", g_failures);
    return 1;
}
