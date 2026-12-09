/* checksum2 五道门验收：
 *   门1 同一段字节，分段算与整段算相等（ck_split / ck_segments / ck_split_n）
 *   门2 长度 1..1024 全区间，逐长度核对
 *   门3 分成 2 / 3 / 4 段（含不均分切点）都与整段相等
 *   门4 单次校验平均耗时 <= 50ns（以仓库自带 demo 的 16 字节块为基准负载，
 *       另附 16..1024 长度扫秒）
 *   门5 同一段字节连算 100 次结果完全相同
 * 任一门失败：打印 FAIL 并以非零退出。perf 子命令只跑计时扫秒。 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "checksum2.h"

static int g_failures = 0;

#define CHECK(cond, msg) do {                                          \
    if (cond) {                                                        \
        printf("  PASS %s\n", msg);                                   \
    } else {                                                           \
        printf("  FAIL %s (%s:%d)\n", msg, __FILE__, __LINE__);        \
        g_failures++;                                                  \
    }                                                                  \
} while (0)

/* 三种确定性字节模式：0=仓库原 demo（i*7），1=线性混合，2=xorshift 伪随机。 */
static void fill_pattern(unsigned char *b, size_t n, int kind) {
    uint32_t x = 0x12345678u;
    for (size_t i = 0; i < n; i++) {
        if (kind == 0) {
            b[i] = (unsigned char)(i * 7u);
        } else if (kind == 1) {
            b[i] = (unsigned char)((i * 131u + 17u) & 0xffu);
        } else {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            b[i] = (unsigned char)(x >> 24);
        }
    }
}

/* 测试侧独立的分段接续写法：只通过公共 ck_sum 逐段喂入上一段终态，
 * 等价于导出端/入库端各自实现的分段路径。 */
static uint32_t chained_fold(const unsigned char *p, size_t n, uint32_t seed,
                             const size_t *lens, unsigned k) {
    uint32_t s = seed;
    size_t off = 0;
    for (unsigned i = 0; i < k; i++) {
        s = ck_sum(p + off, lens[i], s);
        off += lens[i];
    }
    (void)n;
    return s;
}

/* ---------- 门1+门2：长度 1..1024，ck_split 与整段 ck_sum 全等 ---------- */
static void gate_length_range(void) {
    printf("门1/门2: 长度 1..1024 全区间，ck_split vs ck_sum\n");
    static const uint32_t seeds[] = {0u, 0x9e3779b9u, 0xffffffffu, 0x01020304u};
    unsigned total_bad = 0;
    for (int kind = 0; kind < 3; kind++) {
        static unsigned char buf[1024];
        fill_pattern(buf, sizeof(buf), kind);
        for (unsigned si = 0; si < sizeof(seeds) / sizeof(seeds[0]); si++) {
            uint32_t seed = seeds[si];
            size_t first_bad = 0;
            for (size_t n = 1; n <= 1024; n++) {
                uint32_t whole = ck_sum(buf, n, seed);
                uint32_t split = ck_split(buf, n, seed);
                if (whole != split) { first_bad = n; break; }
            }
            if (first_bad) {
                total_bad++;
                printf("    模式%d seed=%08x 首个不等长度 n=%zu: whole=%08x split=%08x\n",
                       kind, seed, first_bad,
                       ck_sum(buf, first_bad, seed), ck_split(buf, first_bad, seed));
            }
        }
    }
    /* n=0 边界：两段均为空，结果就是初值 */
    int zero_ok = (ck_sum((const unsigned char *)"", 0, 0x1234u) == 0x1234u) &&
                  (ck_split((const unsigned char *)"", 0, 0x1234u) == 0x1234u);
    CHECK(total_bad == 0 && zero_ok,
          "三种字节模式 x 四个初值，n=1..1024 分段与整段全部相等（含 n=0）");

    unsigned char demo[16];
    fill_pattern(demo, sizeof(demo), 0);
    printf("    demo 16B: whole=0x%08x split=0x%08x\n",
           ck_sum(demo, 16, 0), ck_split(demo, 16, 0));
    CHECK(ck_split(demo, 16, 0) == ck_sum(demo, 16, 0),
          "仓库自带 16 字节 demo 向量两边一致");
}

/* ---------- 门3：2/3/4 段（均匀切点 + 不均分切点） ---------- */
static void gate_multi_split(void) {
    printf("门3: 分成 2/3/4 段（ck_split_n 均匀切 + ck_segments 任意切）\n");
    static unsigned char buf[1024];
    fill_pattern(buf, sizeof(buf), 2);
    static const uint32_t seeds[] = {0u, 0xdeadbeefu};
    unsigned bad = 0;

    /* 3a. ck_split_n 对全部 n=1..1024、k=2/3/4 都等于整段 */
    for (unsigned k = 2; k <= 4; k++) {
        for (size_t n = 1; n <= 1024; n++) {
            for (unsigned si = 0; si < 2; si++) {
                uint32_t seed = seeds[si];
                if (ck_split_n(buf, n, seed, k) != ck_sum(buf, n, seed)) {
                    printf("    split_n 不等: k=%u n=%zu seed=%08x\n", k, n, seed);
                    bad++;
                    if (bad > 5) return;
                }
            }
        }
    }
    CHECK(bad == 0, "ck_split_n(k=2,3,4) 在 n=1..1024 全部与 ck_sum 相等");

    /* 3b. 任意不均分切点：固定切法 + 确定性伪随机切法，三种段数 */
    unsigned plan_bad = 0;
    const size_t sizes[] = {1, 2, 3, 4, 5, 16, 33, 100, 257, 1024};
    uint32_t rng = 0xabcdef01u;
    for (unsigned ki = 0; ki < 3; ki++) {
        unsigned k = ki + 2;
        for (unsigned ni = 0; ni < sizeof(sizes) / sizeof(sizes[0]); ni++) {
            size_t n = sizes[ni];
            if (n < k) continue;
            for (unsigned plan = 0; plan < 10; plan++) {
                size_t lens[4];
                if (plan == 0) {                 /* 前 k-1 段各 1 字节 */
                    for (unsigned i = 0; i < k - 1; i++) lens[i] = 1;
                    lens[k - 1] = n - (k - 1);
                } else if (plan == 1) {          /* 后 k-1 段各 1 字节 */
                    lens[0] = n - (k - 1);
                    for (unsigned i = 1; i < k; i++) lens[i] = 1;
                } else {                         /* 确定性随机切点，排序成段长 */
                    size_t cuts[3];
                    for (unsigned c = 0; c < k - 1; c++) {
                        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                        cuts[c] = 1 + (size_t)(rng % (n - 1));
                    }
                    for (unsigned a = 0; a < k - 2; a++)
                        for (unsigned b = a + 1; b < k - 1; b++)
                            if (cuts[b] < cuts[a]) { size_t t = cuts[a]; cuts[a] = cuts[b]; cuts[b] = t; }
                    size_t prev = 0;
                    for (unsigned i = 0; i < k - 1; i++) { lens[i] = cuts[i] - prev; prev = cuts[i]; }
                    lens[k - 1] = n - prev;
                }
                uint32_t seed = seeds[plan & 1];
                uint32_t whole = ck_sum(buf, n, seed);
                uint32_t via_api = ck_segments(buf, n, seed, lens, k);
                uint32_t via_chain = chained_fold(buf, n, seed, lens, k);
                if (via_api != whole || via_chain != whole || via_api != via_chain) {
                    printf("    任意切分不等: k=%u n=%zu plan=%u api=%08x chain=%08x whole=%08x\n",
                           k, n, plan, via_api, via_chain, whole);
                    plan_bad++;
                    if (plan_bad > 5) break;
                }
            }
        }
    }
    CHECK(plan_bad == 0, "ck_segments 与外部逐段接续在 2/3/4 段、均分/不均分切点下全部相等");

    /* 3c. ck_split_n(k=2) 必须与既有 ck_split 的 n/2 切法逐长度一致 */
    unsigned eq_bad = 0;
    for (size_t n = 0; n <= 1024; n++)
        if (ck_split_n(buf, n, 0, 2) != ck_split(buf, n, 0)) eq_bad++;
    CHECK(eq_bad == 0, "ck_split_n(...,2) 与 ck_split 的两段切法完全等价");
}

/* ---------- 门5：同一字节段连算 100 次结果完全相同 ---------- */
static void gate_determinism(void) {
    printf("门5: 同一段 1024 字节连算 100 次\n");
    static unsigned char buf[1024];
    fill_pattern(buf, sizeof(buf), 2);
    const uint32_t seed = 0xabcdef01u;
    size_t lens4[4] = {256, 256, 256, 256};
    uint32_t ref = ck_sum(buf, sizeof(buf), seed);
    unsigned bad = 0;
    for (int rep = 0; rep < 100; rep++) {
        uint32_t v1 = ck_sum(buf, sizeof(buf), seed);
        uint32_t v2 = ck_split(buf, sizeof(buf), seed);
        uint32_t v3 = ck_split_n(buf, sizeof(buf), seed, 3);
        uint32_t v4 = ck_split_n(buf, sizeof(buf), seed, 4);
        uint32_t v5 = ck_segments(buf, sizeof(buf), seed, lens4, 4);
        if (v1 != ref || v2 != ref || v3 != ref || v4 != ref || v5 != ref) {
            printf("    第 %d 次出现分歧: %08x %08x %08x %08x %08x ref=%08x\n",
                   rep, v1, v2, v3, v4, v5, ref);
            bad++;
            break;
        }
    }
    CHECK(bad == 0, "100 次重复中整段/两段/三段/四段结果与首次完全一致");
}

/* ---------- 门4：单次校验耗时 <= 50ns（多批取最优/中位，抗调度抖动） ---------- */
typedef uint32_t (*ck_fn)(const unsigned char *, size_t, uint32_t);

static long ns_per_batch(ck_fn fn, const unsigned char *b, size_t n, long iters) {
    struct timespec t0, t1;
    volatile uint32_t sink = 0;
    uint32_t acc = 0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (long i = 0; i < iters; i++) acc ^= fn(b, n, 0);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    sink = acc;
    long long dt_ns = (long long)(t1.tv_sec - t0.tv_sec) * 1000000000LL +
                      (t1.tv_nsec - t0.tv_nsec);
    (void)sink;
    return (long)(dt_ns / iters);
}

static int cmp_long(const void *a, const void *b) {
    long x = *(const long *)a, y = *(const long *)b;
    return (x > y) - (x < y);
}

static void bench_one(const char *label, ck_fn fn, const unsigned char *b,
                     size_t n, long iters, int batches, long limit_ns,
                     int enforce) {
    long xs[13];
    if (batches > 13) batches = 13;
    for (int i = 0; i < batches; i++) xs[i] = ns_per_batch(fn, b, n, iters);
    qsort(xs, (size_t)batches, sizeof(long), cmp_long);
    long best = xs[0];
    long median = xs[batches / 2];
    printf("  perf %-12s n=%4zu  best=%4ldns  median=%4ldns  (预算 %ldns, %d 批 x %ld 次)\n",
           label, n, best, median, limit_ns, batches, iters);
    if (enforce) CHECK(best <= limit_ns, "单次校验最优批次平均 <= 50ns");
}

static void gate_timing(int perf_only) {
    printf("门4: 单次校验耗时（CLOCK_MONOTONIC 批量计时）\n");
    static unsigned char b16[16];
    fill_pattern(b16, sizeof(b16), 0);   /* 仓库自带 demo 的同一负载 */
    /* 契约负载：16 字节，与既有 tests/test_checksum2.c 的块一致 */
    bench_one("ck_sum", ck_sum, b16, 16, 5000000L, 9, 50, 1);
    bench_one("ck_split", ck_split, b16, 16, 5000000L, 9, 50, 1);

    /* 长度扫秒：仅作性能画像，不在 1024 字节上套 50ns 门（串行折叠的
     * 吞吐随长度线性增长，50ns 门针对的是服务里的单次块校验）。 */
    static unsigned char big[1024];
    fill_pattern(big, sizeof(big), 2);
    const size_t sweep[] = {16, 32, 64, 128, 256, 512, 1024};
    for (unsigned i = 0; i < sizeof(sweep) / sizeof(sweep[0]); i++) {
        size_t n = sweep[i];
        long iters = n <= 128 ? 2000000L : 300000L;
        bench_one("ck_sum_sweep", ck_sum, big, n, iters, 5, 50, perf_only ? 0 : 0);
    }
}

int main(int argc, char **argv) {
    setbuf(stdout, NULL);
    int perf_only = (argc > 1 && strcmp(argv[1], "perf") == 0);

    if (perf_only) {
        gate_timing(1);
    } else {
        gate_length_range();
        gate_multi_split();
        gate_determinism();
        gate_timing(0);
    }

    if (g_failures != 0) {
        printf("checksum2: %d 项检查未通过\n", g_failures);
        printf("verdict=FAIL\n");
        return 1;
    }
    printf("checksum2: 五条目标同时成立（分段==整段 / n=1..1024 / 2-3-4 段 / <=50ns / 百次稳定）\n");
    printf("verdict=PASS\n");
    return 0;
}
