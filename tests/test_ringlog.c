#include <stdio.h>
#include <time.h>
#include "ringlog.h"

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (cond) { printf("  PASS %s\n", msg); } \
    else { printf("  FAIL %s\n", msg); failures++; } \
} while (0)

static int drain(rlog_t *l, int *out, int max) {
    int n = 0;
    while (n < max && rlog_read(l, &out[n])) n++;
    return n;
}

static long ns_per_call(void (*fn)(rlog_t *), rlog_t *l, long iters) {
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (long i = 0; i < iters; i++) fn(l);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    long ns = (t1.tv_sec - t0.tv_sec) * 1000000000L + (t1.tv_nsec - t0.tv_nsec);
    return ns / iters;
}

static volatile int sink;

static void do_write(rlog_t *l) { rlog_write(l, 1); }
static void do_rw(rlog_t *l) {
    int x;
    rlog_read(l, &x);      /* 缓冲由紧随的写补满，读始终走命中路径 */
    sink = x;
    rlog_write(l, 1);
}

int main(void) {
    setbuf(stdout, NULL);

    /* 目标 3：未写满时顺序与写入完全一致，条数精确 */
    {
        rlog_t l;
        rlog_init(&l);
        for (int i = 0; i < RL; i++) rlog_write(&l, i);
        int got[RL * 2];
        int n = drain(&l, got, RL * 2);
        int ordered = (n == RL);
        for (int i = 0; ordered && i < n; i++) ordered = (got[i] == i);
        printf("test1: 写满容量 %d 条后一次性读\n", RL);
        CHECK(n == RL, "未覆盖时读出条数等于容量");
        CHECK(ordered, "读出顺序与写入顺序一致");
    }

    /* 目标 1/2/3/5：连续写 4 倍容量，读端只拿到最近一个容量窗口 */
    {
        rlog_t l;
        rlog_init(&l);
        long total = 4L * RL;
        for (long i = 0; i < total; i++) rlog_write(&l, (int)i);
        int got[RL * 2];
        int n = drain(&l, got, RL * 2);
        int ordered = (n == RL);
        for (int i = 0; ordered && i < n; i++) ordered = (got[i] == (int)(total - RL + i));
        printf("test2: 连续写 %ld 条（4 倍容量）后一次性读\n", total);
        CHECK(n == RL, "读出条数不超过容量且恰好为容量");
        CHECK(ordered, "全部为最近一次容量内的内容且按写入顺序排列");
        CHECK(got[0] == (int)(total - RL), "覆盖后第一条即最旧可读位置(后退生效)");
        CHECK((long)rlog_lost(&l) == total - RL, "覆盖计数等于被丢弃条数");
    }

    /* 目标 1：边写边读期间发生覆盖，读指针立即后退，不暴露被覆盖槽位 */
    {
        rlog_t l;
        rlog_init(&l);
        for (int i = 1; i <= 10; i++) rlog_write(&l, i);
        int v;
        rlog_read(&l, &v);              /* 消费 1，r=1，窗口 [1,11) */
        for (int i = 11; i <= 20; i++) rlog_write(&l, i);  /* 再写 10 条，中途覆盖 */
        int got[RL * 2];
        int n = drain(&l, got, RL * 2);
        int ordered = (n == RL);
        for (int i = 0; ordered && i < n; i++) ordered = (got[i] == 20 - RL + 1 + i);
        printf("test3: 部分消费后继续写至覆盖（共写 20 条）\n");
        CHECK(n == RL, "覆盖后可读条数仍不超过容量");
        CHECK(ordered, "读出的 16 条恰为 5..20 且顺序正确");
        CHECK(got[0] == 5, "读端已立即后退到最旧可读位置 5");
    }

    /* 目标 4：单次读写均不超过 40ns（无系统调用、无循环，O(1)） */
    {
        rlog_t l;
        rlog_init(&l);
        long iters = 10000000L;
        long wns = ns_per_call(do_write, &l, iters);
        rlog_init(&l);
        for (int i = 0; i < RL; i++) rlog_write(&l, i);  /* 预填满，基准期间恒满 */
        long rwns = ns_per_call(do_rw, &l, iters);
        long rns = rwns - wns;   /* 读+写 减 纯写 = 纯读耗时 */
        if (rns < 0) rns = 0;
        printf("test4: 各 %ld 次调用的平均耗时\n", iters);
        printf("  write=%ldns read=%ldns（预算 40ns）\n", wns, rns);
        CHECK(wns <= 40, "单次写入不超过 40ns");
        CHECK(rns <= 40, "单次读取不超过 40ns");
    }

    if (failures) {
        printf("ringlog: %d 项检查未通过\n", failures);
        return 1;
    }
    printf("ringlog: 全部检查通过\n");
    return 0;
}
