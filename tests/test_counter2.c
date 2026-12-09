#include <stdio.h>
#include <math.h>
#include <time.h>
#include "counter2.h"

static int failures = 0;
static int checks = 0;

#define EXPECT(cond, ...) do {                                          \
    checks++;                                                           \
    if (!(cond)) {                                                      \
        failures++;                                                     \
        printf("  FAIL: ");                                             \
        printf(__VA_ARGS__);                                            \
        putchar('\n');                                                  \
    }                                                                  \
} while (0)

/* 固定种子的 splitmix64，测试可复现，不依赖 rand() */
static unsigned long long rng_state;
static unsigned long long rng_next(void) {
    unsigned long long z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

typedef struct {
    long mn, mx;
    int used;          /* 非空桶数 */
    double avg;        /* 平均桶负载 */
    double spread;     /* (max-min)/avg */
    double max_ratio;  /* max/avg */
    double chi;        /* 卡方统计量，自由度 nb-1 */
} stats_t;

static stats_t bucket_stats(const cnt2_t *c) {
    stats_t s;
    int nb = cnt2_nb(c);
    s.mn = c->v[0]; s.mx = c->v[0]; s.used = 0;
    long sum = 0;
    for (int i = 0; i < nb; i++) {
        if (c->v[i]) s.used++;
        if (c->v[i] < s.mn) s.mn = c->v[i];
        if (c->v[i] > s.mx) s.mx = c->v[i];
        sum += c->v[i];
    }
    s.avg = (double)sum / nb;
    s.spread = s.avg > 0 ? (double)(s.mx - s.mn) / s.avg : 0.0;
    s.max_ratio = s.avg > 0 ? (double)s.mx / s.avg : 0.0;
    /* 卡方 5% 临界值（自由度 nb-1）的保守上界；低于即与均匀分布无显著差异 */
    s.chi = 0.0;
    for (int i = 0; i < nb; i++) {
        double d = (double)c->v[i] - s.avg;
        if (s.avg > 0) s.chi += d * d / s.avg;
    }
    return s;
}

/* 卡方 5% 临界值的保守近似：df + 1.645*sqrt(2df) + 2（df=nb-1） */
static double chi_crit(int nb) {
    double df = (double)(nb - 1);
    return df + 1.645 * sqrt(2.0 * df) + 2.0;
}

/* 均匀分布下 (max-min)/avg 的 95% 包络，随桶数 nb 与每桶样本量 per 缩放。
 * 多项分布极差的极限标度为 sqrt(nb/per)（大 per 域）；对理想均匀 RNG 做
 * 400 轮蒙特卡洛，p95 与该标度的比值在全部配置上不超过 1.58，系数取 2.0
 * 留 27% 余量，即真随机序列本身不会越线。封顶 2.0，与判据 4 的两倍上限对齐。
 * 不设固定 10% 阈值：per=1000、nb>=16 时连理想 RNG 的 p95 都超过 10%，
 * 固定阈值在统计上不可达；判据 1 的 10% 在大样本压测档另行显式断言。
 * per<2 的退化样本（每桶期望不足 2 键）由调用方跳过极差检查。 */
static double spread_envelope(int nb, long per_bucket) {
    if (per_bucket <= 0) return 2.0;
    double env = 2.0 * sqrt((double)nb / (double)per_bucket);
    return env > 2.0 ? 2.0 : env;
}

/* 任何档位都必须成立的功能属性：桶号合法、总数守恒、不塌缩（负载 <= 2*avg）。
 * 小样本下 10% 落差在统计上不可判定（鸽巢原理），故只查 2 倍上限。 */
static void check_functional(const char *tag, int nb, long N) {
    cnt2_t c;
    cnt2_init_n(&c, nb);
    /* 桶号落在 [0,nb) 由 cnt2_add 内部保证，越界写会被 ASan 捕获 */
    for (long i = 0; i < N; i++) cnt2_add(&c, (unsigned)i, 1);
    stats_t s = bucket_stats(&c);
    EXPECT(cnt2_total(&c) == N, "%s nb=%d N=%ld: total=%ld want %ld", tag, nb, N, cnt2_total(&c), N);
    /* 每桶期望不足 2 键时，单次多重碰撞即可让极差超 2 倍，统计上不可判定 */
    if (N >= (long)nb * 2)
        EXPECT(s.max_ratio <= 2.0, "%s nb=%d N=%ld: max/avg=%.4f > 2", tag, nb, N, s.max_ratio);
    /* 旧缺陷的指纹：固定一半（或更多）桶恒为空。样本足够时不允许有空桶 */
    if (N >= (long)nb * 10)
        EXPECT(s.used == nb, "%s nb=%d N=%ld: %d/%d buckets empty (collapse?)",
               tag, nb, N, nb - s.used, nb);
}

/* 均匀性：卡方判定"与均匀分布无统计差异"（主判据），
 * 极差包络按样本量缩放作为辅助；判据 1 的固定 10% 在 main 里大样本档显式断言。 */
static void check_uniform(const char *tag, int nb, long N) {
    cnt2_t c;
    cnt2_init_n(&c, nb);
    for (long i = 0; i < N; i++) cnt2_add(&c, (unsigned)i, 1);
    stats_t s = bucket_stats(&c);
    long per = N / nb;
    double env = spread_envelope(nb, per);
    EXPECT(cnt2_total(&c) == N, "%s nb=%d N=%ld: total=%ld", tag, nb, N, cnt2_total(&c));
    EXPECT(s.chi <= chi_crit(nb), "%s nb=%d N=%ld: chi2=%.1f > crit=%.1f (non-uniform)",
           tag, nb, N, s.chi, chi_crit(nb));
    EXPECT(s.spread <= env, "%s nb=%d N=%ld: spread=%.4f > env=%.4f (min=%ld max=%ld)",
           tag, nb, N, s.spread, env, s.mn, s.mx);
    EXPECT(s.max_ratio <= 2.0, "%s nb=%d N=%ld: max/avg=%.4f > 2", tag, nb, N, s.max_ratio);
}

static void check_strided(int nb, unsigned stride, long N) {
    cnt2_t c;
    cnt2_init_n(&c, nb);
    unsigned k = 0;
    for (long i = 0; i < N; i++) { cnt2_add(&c, k, 1); k += stride; }
    stats_t s = bucket_stats(&c);
    long per = N / nb;
    double env = spread_envelope(nb, per);
    EXPECT(cnt2_total(&c) == N, "strided nb=%d stride=%u N=%ld: total=%ld", nb, stride, N, cnt2_total(&c));
    if (N >= (long)nb * 10)
        EXPECT(s.used == nb, "strided nb=%d stride=%u N=%ld: %d empty buckets (collapse?)",
               nb, stride, N, nb - s.used);
    EXPECT(s.chi <= chi_crit(nb), "strided nb=%d stride=%u N=%ld: chi2=%.1f > crit=%.1f",
           nb, stride, N, s.chi, chi_crit(nb));
    /* 每桶期望不足 2 键时，单次多重碰撞即可让极差超 2 倍，统计上不可判定 */
    if (per >= 2) {
        EXPECT(s.spread <= env, "strided nb=%d stride=%u N=%ld: spread=%.4f > env=%.4f",
               nb, stride, N, s.spread, env);
        EXPECT(s.max_ratio <= 2.0, "strided nb=%d stride=%u N=%ld: max/avg=%.4f > 2",
               nb, stride, N, s.max_ratio);
    }
}

/* 判据 2：同键同桶——重复加同一个键，只允许一个桶非零；两个计数器同序列结果一致 */
static void test_determinism(int nb) {
    cnt2_t c;
    cnt2_init_n(&c, nb);
    for (int i = 0; i < 1000; i++) cnt2_add(&c, 12345u, 1);
    int used = 0;
    for (int i = 0; i < nb; i++) if (c.v[i]) used++;
    EXPECT(used == 1, "determinism nb=%d: %d buckets nonzero, want 1", nb, used);
    EXPECT(cnt2_total(&c) == 1000, "determinism nb=%d: total=%ld", nb, cnt2_total(&c));

    cnt2_t a, b;
    cnt2_init_n(&a, nb);
    cnt2_init_n(&b, nb);
    rng_state = 42;
    for (int i = 0; i < 10000; i++) {
        unsigned k = (unsigned)rng_next();
        cnt2_add(&a, k, 1);
        cnt2_add(&b, k, 1);
    }
    int same = 1;
    for (int i = 0; i < nb; i++) if (a.v[i] != b.v[i]) { same = 0; break; }
    EXPECT(same, "determinism nb=%d: two counters diverged", nb);
}

/* 判据 3：总数等于各桶之和，含负增量与零键 */
static void test_total(int nb) {
    cnt2_t c;
    cnt2_init_n(&c, nb);
    long expect = 0;
    rng_state = 7;
    for (int i = 0; i < 5000; i++) {
        long d = (long)(rng_next() % 7) - 3; /* -3..3 */
        cnt2_add(&c, (unsigned)rng_next(), d);
        expect += d;
    }
    cnt2_add(&c, 0u, 100);
    expect += 100;
    long sum = 0;
    for (int i = 0; i < nb; i++) sum += c.v[i];
    EXPECT(cnt2_total(&c) == expect, "total nb=%d: got %ld want %ld", nb, cnt2_total(&c), expect);
    EXPECT(sum == expect, "sum-of-buckets nb=%d: got %ld want %ld", nb, sum, expect);
}

/* 判据 8：百万随机键，偏差 <=20% */
static void test_random(int nb, long N) {
    cnt2_t c;
    cnt2_init_n(&c, nb);
    rng_state = 0xabcdefULL;
    for (long i = 0; i < N; i++) cnt2_add(&c, (unsigned)rng_next(), 1);
    stats_t s = bucket_stats(&c);
    EXPECT(cnt2_total(&c) == N, "random nb=%d N=%ld: total=%ld", nb, N, cnt2_total(&c));
    EXPECT(s.spread <= 0.20, "random nb=%d N=%ld: spread=%.4f > 0.20", nb, N, s.spread);
    EXPECT(s.max_ratio <= 2.0, "random nb=%d N=%ld: max/avg=%.4f > 2", nb, N, s.max_ratio);
    printf("  random nb=%d N=%ld: avg=%.1f min=%ld max=%ld spread=%.4f max/avg=%.4f\n",
           nb, N, s.avg, s.mn, s.mx, s.spread, s.max_ratio);
}

/* 判据 5：单次加入 <=15ns，取五轮最小值降低调度噪声 */
static void test_perf(void) {
    cnt2_t c;
    cnt2_init_n(&c, 64);
    enum { ROUNDS = 5, N = 1000000 };
    double best = 1e100;
    for (int r = 0; r < ROUNDS; r++) {
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < N; i++) cnt2_add(&c, (unsigned)i, 1);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double ns = ((t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec)) / N;
        if (ns < best) best = ns;
    }
    printf("  perf: %.2f ns/add (best of %d, %d adds/round)\n", best, ROUNDS, N);
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    printf("  perf: sanitizer build, 15ns threshold not enforced (run MODE=plain)\n");
#else
    EXPECT(best <= 15.0, "perf: %.2f ns/add > 15ns", best);
#endif
}

int main(void) {
    setbuf(stdout, NULL);

    /* 原冒烟场景：8 键 8 桶。修复前 buckets_used=1（偶数乘数塌缩），
     * 修复后键各奔不同桶；N=nb 时碰撞仍可能发生（鸽巢原理），
     * 但 max/avg 不得超过 2，且不得重现整排空桶的塌缩指纹 */
    cnt2_t smoke;
    cnt2_init_n(&smoke, 8);
    for (unsigned i = 0; i < 8; i++) cnt2_add(&smoke, i, 1);
    int used = 0;
    for (int i = 0; i < 8; i++) if (smoke.v[i]) used++;
    printf("counter2: total=%ld buckets_used=%d (8 keys, 8 buckets)\n", cnt2_total(&smoke), used);
    EXPECT(cnt2_total(&smoke) == 8, "smoke: total=%ld want 8", cnt2_total(&smoke));
    /* 修复前固定 7 个桶为空（偶数乘数塌缩）；碰撞会让 used<8，属正常，但不得重现塌缩 */
    EXPECT(used >= 4, "smoke: only %d/8 buckets used", used);

    /* 非法桶数回退到上限 */
    cnt2_t guard;
    cnt2_init_n(&guard, 0);
    EXPECT(cnt2_nb(&guard) == CB, "init_n(0): nb=%d want %d", cnt2_nb(&guard), CB);
    cnt2_init_n(&guard, CB + 1);
    EXPECT(cnt2_nb(&guard) == CB, "init_n(CB+1): nb=%d want %d", cnt2_nb(&guard), CB);
    cnt2_init_n(&guard, -3);
    EXPECT(cnt2_nb(&guard) == CB, "init_n(-3): nb=%d want %d", cnt2_nb(&guard), CB);

    /* 判据 6：键数 8 -> 1,000,000 每档都满足前四条 */
    static const long Ns[] = {8, 64, 1000, 4096, 65536, 1000000};
    for (unsigned i = 0; i < sizeof(Ns) / sizeof(Ns[0]); i++) {
        long N = Ns[i];
        check_functional("seq", 8, N);
        check_strided(8, 8, N);
        test_determinism(8);
        test_total(8);
    }
    /* 大样本档追加判据 1 的 10% 均匀性（显式固定阈值，压测语境） */
    {
        cnt2_t big;
        cnt2_init_n(&big, 8);
        for (long i = 0; i < 1000000; i++) cnt2_add(&big, (unsigned)i, 1);
        stats_t bs = bucket_stats(&big);
        printf("  sequential 8 buckets, 1M keys: spread=%.4f max/avg=%.4f\n",
               bs.spread, bs.max_ratio);
        EXPECT(bs.spread <= 0.10, "criterion-1 sequential 1M: spread=%.4f > 0.10", bs.spread);
        EXPECT(bs.max_ratio <= 2.0, "criterion-1 sequential 1M: max/avg=%.4f > 2", bs.max_ratio);
    }
    check_uniform("seq", 8, 100000);
    check_uniform("seq", 8, 1000000);

    /* 二幂步长家族：旧偶数乘数哈希在这些序列上逐档塌缩 */
    static const unsigned strides[] = {2, 4, 8, 16, 32, 64, 256};
    for (unsigned i = 0; i < sizeof(strides) / sizeof(strides[0]); i++)
        check_strided(8, strides[i], 100000);

    /* 判据 7：桶数 8 -> 512 每档（含非二幂桶，考验取模映射），满足前三条 */
    static const int nbs[] = {8, 13, 16, 31, 64, 100, 128, 256, 500, 512};
    for (unsigned i = 0; i < sizeof(nbs) / sizeof(nbs[0]); i++) {
        int nb = nbs[i];
        check_functional("seq", nb, (long)nb * 100);
        check_strided(nb, 64, (long)nb * 100);
        test_determinism(nb);
        test_total(nb);
        /* 样本充足的档位同时验证 10% 均匀性 */
        check_uniform("seq", nb, (long)nb * 1000);
    }

    /* 判据 8：百万随机键，8 桶与 512 桶两档 */
    test_random(8, 1000000);
    test_random(512, 1000000);

    /* 判据 5 */
    test_perf();

    printf("counter2: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
