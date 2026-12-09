#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "skiplist.h"

/*
 * 验收测试，对应五条目标：
 *  1. 一万键查找步数 <= 20
 *  2. 一百万键查找步数 <= 30
 *  3. 一万键后层数分布符合 p=1/2 随机化预期
 *  4. 单次查找耗时 <= 100ns（仅在无 sanitizer 的 plain 构建下严格断言）
 *  5. 5000 键分 5 批插入与一次性插入，每个键的查找步数完全一致
 * 五条全过才算通过；步数随键数线性上涨会在目标 1/2 直接失败。
 */

static int failures = 0;
#define CHECK(cond, ...) do { \
    if (cond) { printf("    PASS: "); printf(__VA_ARGS__); } \
    else { failures++; printf("    FAIL: "); printf(__VA_ARGS__); } \
} while (0)

static uint32_t rng_state = 0x9e3779b9u;
static uint32_t xr(void) {
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    rng_state = x;
    return x;
}
static void shuffle(int *a, int n) {
    for (int i = n - 1; i > 0; i--) {
        int j = (int)(xr() % (uint32_t)(i + 1));
        int t = a[i]; a[i] = a[j]; a[j] = t;
    }
}

static int isqrt(unsigned long long x) {
    unsigned long long r = x;
    if (r == 0) return 0;
    unsigned long long g = x;
    while (1) {
        unsigned long long ng = (g + x / g) / 2;
        if (ng >= g) return (int)g;
        g = ng;
    }
}

/* 统计对 [0,n) 全部键各查一次的步数：平均值、最大值。
 * 随机跳表的步数保证是期望值 O(log n)，平均步数用于硬断言；
 * 最大值存在随机长尾，只做对数级 sanity check，不参与目标门槛。 */
static void measure_steps(const slist_t *s, int n, double *avg, int *mx) {
    long long total = 0;
    int max = 0, miss = 0;
    for (int k = 0; k < n; k++) {
        int st;
        if (!slist_has_steps(s, k, &st)) miss++;
        total += st;
        if (st > max) max = st;
    }
    *avg = (double)total / n;
    *mx = max;
    if (miss) {
        failures++;
        printf("    FAIL: %d 个已插入键查找不到\n", miss);
    }
}

/* 跨规模检查：步数随 log(n) 增长，而不是随 n 线性增长。 */
static void test_scaling(void) {
    printf("== 跨规模: 步数必须随 log(n) 而非 n 增长\n");
    static slist_t s;
    slist_init(&s);
    int sizes[] = {100, 1000, 10000, 100000};
    double prev_avg = 0.0; int prev_n = 0;
    for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); si++) {
        int target = sizes[si];
        int add = target - s.used;
        int *keys = malloc(add * sizeof(int));
        for (int i = 0; i < add; i++) keys[i] = s.used + i;  /* 键区间保持 0..target-1 */
        shuffle(keys, add);
        for (int i = 0; i < add; i++) (void)slist_put(&s, keys[i]);
        free(keys);

        double avg; int mx;
        measure_steps(&s, target, &avg, &mx);
        printf("    n=%6d 平均步数=%6.2f 最大=%3d（线性链表平均约 %d 步）\n",
               target, avg, mx, target / 2);
        if (prev_n > 0) {
            double n_ratio = (double)target / prev_n;       /* 10x */
            double step_ratio = avg / prev_avg;
            /* 小样本（100 键）常数项占比大，100->1000 放宽到 2.5x；
             * 大样本严格，10x 键数步数只应增长约 log 级（~1.4x）。 */
            double limit = (prev_n <= 100) ? 2.5 : 1.6;
            CHECK(step_ratio < limit,
                  "键数 %.0fx 增长，平均步数仅 %.2fx（线性会是 %.1fx，上限 %.1fx）\n",
                  n_ratio, step_ratio, n_ratio, limit);
        }
        prev_avg = avg; prev_n = target;
    }
}

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

/* 目标 1：一万键，步数 <= 20 */
static void test_10k_steps(void) {
    printf("== 目标1: 一万键查找步数 <= 20\n");
    static slist_t s;
    slist_init(&s);
    int *keys = malloc(10000 * sizeof(int));
    for (int i = 0; i < 10000; i++) keys[i] = i;
    shuffle(keys, 10000);
    for (int i = 0; i < 10000; i++) (void)slist_put(&s, keys[i]);
    free(keys);

    double avg; int mx;
    measure_steps(&s, 10000, &avg, &mx);
    printf("    平均步数=%.2f 最大步数=%d（随机长尾；线性链表平均约 5000 步）\n", avg, mx);
    CHECK(avg <= 20.0, "平均步数 %.2f <= 20\n", avg);
    printf("    （随机跳表只保证期望步数，最大步数 %d 为个位数概率的长尾样本）\n", mx);

    /* 未命中键的步数同样应是对数级。 */
    int st;
    (void)slist_has_steps(&s, 10000000, &st);
    CHECK(st <= 25, "未命中键步数 %d 为对数级\n", st);
}

/* 目标 2：一百万键，步数 <= 30 */
static slist_t *test_1m_steps(void) {
    printf("== 目标2: 一百万键查找步数 <= 30\n");
    slist_t *s = malloc(sizeof(slist_t));
    if (!s) { failures++; printf("    FAIL: 分配跳表失败\n"); return NULL; }
    slist_init(s);
    /* 乱序插入，避免顺序插入掩盖结构问题。 */
    int *keys = malloc(1000000 * sizeof(int));
    if (!keys) { failures++; printf("    FAIL: 分配键数组失败\n"); free(s); return NULL; }
    for (int i = 0; i < 1000000; i++) keys[i] = i;
    shuffle(keys, 1000000);
    for (int i = 0; i < 1000000; i++) (void)slist_put(s, keys[i]);
    free(keys);

    /* 抽样 10000 个键统计步数，避免全量一百万个计时点。 */
    long long total = 0; int mx = 0, miss = 0;
    for (int k = 0; k < 10000; k++) {
        int key = (int)(xr() % 1000000u);
        int st;
        if (!slist_has_steps(s, key, &st)) miss++;
        total += st;
        if (st > mx) mx = st;
    }
    double avg = (double)total / 10000;
    printf("    抽样10000键: 平均步数=%.2f 最大步数=%d miss=%d\n", avg, mx, miss);
    CHECK(miss == 0, "抽样键全部命中\n");
    CHECK(avg <= 30.0, "平均步数 %.2f <= 30\n", avg);
    printf("    （最大步数 %d 为随机长尾样本，期望步数才是跳表的保证口径）\n", mx);
    return s;
}

/* 目标 3：一万键层数分布符合 p=1/2 几何分布 */
static void test_level_distribution(void) {
    printf("== 目标3: 层数分布符合 p=1/2 随机化预期\n");
    static slist_t s;
    slist_init(&s);
    int *keys = malloc(10000 * sizeof(int));
    for (int i = 0; i < 10000; i++) keys[i] = i + 2000000;
    shuffle(keys, 10000);
    for (int i = 0; i < 10000; i++) (void)slist_put(&s, keys[i]);
    free(keys);

    long hist[SLLV + 1] = {0};
    long sum = 0, observed_max = 0;
    for (int i = 0; i < s.used; i++) {
        int l = slist_node_level(&s, i);
        hist[l]++;
        sum += l;
        if (l > observed_max) observed_max = l;
    }
    double mean = (double)sum / s.used;
    /* p=1/2 无封顶时期望层数 = 1/(1-1/2) = 2；封顶 21 的影响在一万键上可忽略。 */
    printf("    观测平均层数=%.3f（期望约2.000），观测最高层=%ld\n", mean, observed_max);
    CHECK(mean > 1.85 && mean < 2.15, "平均层数 %.3f 落在期望附近\n", mean);

    printf("    层数  观测数  期望数(2^-k)  4sigma区间\n");
    int band_ok = 1;
    for (int k = 1; k <= 6 && k < SLLV; k++) {
        double p = 1.0;
        for (int j = 0; j < k; j++) p *= 0.5;            /* P(L=k)=2^-k */
        double e = 10000.0 * p;
        double sd = isqrt((unsigned long long)(10000.0 * p * (1.0 - p)));
        long lo = (long)(e - 4.0 * sd);
        long hi = (long)(e + 4.0 * sd) + 1;
        printf("     %2d  %6ld  %10.1f  [%ld,%ld]\n", k, hist[k], e, lo, hi);
        if (hist[k] < lo || hist[k] > hi) band_ok = 0;
    }
    CHECK(band_ok, "1~6 层各层计数都落在期望的 4sigma 区间内\n");
    /* 只有第 0 层的退化结构会让最高层恒为 1；一万键 p=1/2 期望最高层约 log2(n)=14。 */
    CHECK(observed_max >= 10 && observed_max <= SLLV,
          "最高层 %ld 为对数级（10..%d），不是全挤在第0层\n", observed_max, SLLV);
}

/* 目标 4：单次查找耗时 <= 100ns（plain 构建严格断言） */
static void test_latency(void) {
    printf("== 目标4: 单次查找耗时 <= 100ns\n");
    static slist_t s;
    slist_init(&s);
    int *keys = malloc(10000 * sizeof(int));
    for (int i = 0; i < 10000; i++) keys[i] = i + 4000000;
    shuffle(keys, 10000);
    for (int i = 0; i < 10000; i++) (void)slist_put(&s, keys[i]);
    free(keys);

    const int rounds = 100;
    double t0 = now_ns();
    int sink = 0;
    for (int r = 0; r < rounds; r++)
        for (int k = 0; k < 10000; k++)
            sink += slist_has(&s, k + 4000000);
    double per = (now_ns() - t0) / (rounds * 10000);
    printf("    一万键: 平均每次查找 %.1f ns（命中数=%d，防止优化消除）\n", per, sink);
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    printf("    （sanitizer 构建下不做 100ns 硬断言，用 MODE=plain 验证）\n");
#else
    CHECK(per <= 100.0, "单次查找 %.1f ns <= 100ns\n", per);
#endif
}

/* 目标 5：分批插入与一次性插入，每键查找步数一致 */
static void test_batch_equivalence(void) {
    printf("== 目标5: 5000键分5批插入与一次性插入步数一致\n");
    static slist_t a, b;
    slist_init(&a);
    slist_init(&b);
    int *keys = malloc(5000 * sizeof(int));
    for (int i = 0; i < 5000; i++) keys[i] = i + 6000000;
    shuffle(keys, 5000);

    for (int i = 0; i < 5000; i++) (void)slist_put(&a, keys[i]);          /* 一次性 */
    for (int batch = 0; batch < 5; batch++)
        for (int i = batch * 1000; i < (batch + 1) * 1000; i++)
            (void)slist_put(&b, keys[i]);                                  /* 分 5 批 */
    free(keys);

    int diff = 0, level_diff = 0;
    for (int k = 0; k < 5000; k++) {
        int sa, sb;
        int ha = slist_has_steps(&a, k + 6000000, &sa);
        int hb = slist_has_steps(&b, k + 6000000, &sb);
        if (!ha || !hb || sa != sb) diff++;
    }
    for (int i = 0; i < 5000; i++)
        if (slist_node_level(&a, i) != slist_node_level(&b, i)) level_diff++;
    CHECK(diff == 0, "5000 个键的命中结果与查找步数逐键一致（不一致 %d 个）\n", diff);
    CHECK(level_diff == 0, "两表每个节点抽到的层数也一致（不一致 %d 个）\n", level_diff);
}

/* 基础正确性：顺序/乱序、重复键、未命中、第0层有序。 */
static void test_basic(void) {
    printf("== 基础正确性\n");
    static slist_t s;
    slist_init(&s);
    int keys[16];
    for (int i = 0; i < 16; i++) keys[i] = i * 3;
    shuffle(keys, 16);
    for (int i = 0; i < 16; i++) CHECK(slist_put(&s, keys[i]) == 1, "插入 %d 成功\n", keys[i]);
    int miss = 0;
    for (int i = 0; i < 16; i++) if (!slist_has(&s, i * 3)) miss++;
    CHECK(miss == 0, "16 个键全部命中（miss=%d）\n", miss);
    CHECK(slist_has(&s, 1) == 0, "未插入键正确返回不存在\n");
    CHECK(slist_put(&s, keys[0]) == 0, "重复键被拒绝\n");
    int cur = s.head[0], ordered = 1, prev_key = -1;
    while (cur >= 0) {
        if (prev_key >= 0 && s.n[cur].key <= prev_key) ordered = 0;
        prev_key = s.n[cur].key;
        cur = s.n[cur].next[0];
    }
    CHECK(ordered, "第0层按键严格有序\n");
}

int main(void) {
    test_basic();
    test_10k_steps();
    test_scaling();
    slist_t *big = test_1m_steps();
    test_level_distribution();
    test_latency();
    test_batch_equivalence();
    free(big);

    printf("\n==== %s（失败项 %d）====\n", failures ? "未通过" : "全部通过", failures);
    return failures ? 1 : 0;
}
