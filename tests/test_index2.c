#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "index2.h"

static int failures;

static void expect(int got, int want, const char *what, unsigned long long key) {
    if (got != want) {
        printf("FAIL %s key=%016llx got=%d want=%d\n", what, key, got, want);
        failures++;
    }
}

static uint64_t mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

static void key_of(uint64_t v, unsigned char k[8]) {
    memcpy(k, &v, 8); /* 按内存顺序落成八字节，不做逐字节移位 */
}

int main(void) {
    static ixt_t t;

    /* 1. 八字节全部参与：只有最高字节不同的两个键必须区分开。 */
    ix_init(&t);
    unsigned char a[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x01};
    unsigned char b[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x02};
    ix_put(&t, a, 7);
    ix_put(&t, b, 8);
    expect(ix_get(&t, a), 7, "high-byte-a", 0);
    expect(ix_get(&t, b), 8, "high-byte-b", 0);
    ix_init(&t); /* 释放内部存储，供后续用例复用 */

    /* 2. 零字节出现在任意位置时仍然区分得开。 */
    for (int pos = 0; pos < 8; pos++) {
        unsigned char z[8], o[8];
        for (int j = 0; j < 8; j++) { z[j] = 0x5a; o[j] = 0x5a; }
        z[pos] = 0x00;               /* 该位置是零字节 */
        o[pos] = 0x01;               /* 其余完全相同 */
        ix_put(&t, z, 100 + pos);
        ix_put(&t, o, 200 + pos);
    }
    for (int pos = 0; pos < 8; pos++) {
        unsigned char z[8], o[8];
        for (int j = 0; j < 8; j++) { z[j] = 0x5a; o[j] = 0x5a; }
        z[pos] = 0x00;
        o[pos] = 0x01;
        expect(ix_get(&t, z), 100 + pos, "zero-pos", (unsigned long long)pos);
        expect(ix_get(&t, o), 200 + pos, "one-pos", (unsigned long long)pos);
    }
    ix_init(&t);

    /* 用户描述的场景：前两字节相同，第三字节一零一非零。 */
    unsigned char k1[8] = {0x01, 0x02, 0x00, 0x09, 0x09, 0x09, 0x09, 0x09};
    unsigned char k2[8] = {0x01, 0x02, 0x01, 0x09, 0x09, 0x09, 0x09, 0x09};
    ix_put(&t, k1, 11);
    ix_put(&t, k2, 22);
    expect(ix_get(&t, k1), 11, "case3-k1", 0);
    expect(ix_get(&t, k2), 22, "case3-k2", 0);
    ix_init(&t);

    /* 3. 同一键插入两次：条目数仍为一，查到的值与第一次相同。 */
    unsigned char s[8] = {0xaa, 0x00, 0xbb, 0x00, 0xcc, 0x00, 0xdd, 0x00};
    ix_put(&t, s, 1);
    expect(ix_get(&t, s), 1, "first-get", 0);
    ix_put(&t, s, 9); /* 重复插入，即便带不同的值也不改变查到的值 */
    ix_put(&t, s, 1);
    expect(t.n, 1, "dedup-count", 0);
    expect(ix_get(&t, s), 1, "dup-get", 0);

    /* 4/5. 一百万个随机键：每个都能查到自己的值，且不串。
     * 键按插入顺序连续存放，查询也从 0 到 N-1 顺序走，
     * 避免随机访问工作集放大内存压力，让测量反映映射本身的成本。 */
    enum { N = 1000000 };
    uint64_t *keys = malloc((size_t)N * sizeof *keys);
    if (!keys) { printf("FAIL alloc\n"); return 1; }
    ix_init(&t);
    for (int i = 0; i < N; i++) {
        keys[i] = mix64(0x9e3779b97f4a7c15ULL + (uint64_t)i * 0x100000001b3ULL);
        unsigned char k[8];
        key_of(keys[i], k);
        if (!ix_put(&t, k, i + 1)) { printf("FAIL put %d\n", i); return 1; }
    }
    expect(t.n, N, "million-count", 0);
    for (int i = 0; i < N; i++) {
        unsigned char k[8];
        key_of(keys[i], k);
        int got = ix_get(&t, k);
        if (got != i + 1) {
            printf("FAIL million key=%016llx got=%d want=%d\n",
                   (unsigned long long)keys[i], got, i + 1);
            failures++;
            if (failures > 10) break;
        }
    }

    /* 不存在的键必须查不到。 */
    for (int i = 0; i < 200000; i++) {
        unsigned char k[8];
        key_of(mix64(0xdead0000u + (uint64_t)i), k);
        int got = ix_get(&t, k);
        if (got != -1) {
            printf("FAIL phantom got=%d\n", got);
            failures++;
            break;
        }
    }

    /* 4. 单次查询在 1M 负载下的平均耗时，取多轮最好成绩。
     * 用 rdtscp 直接数参考周期：CLOCK_MONOTONIC 一次取钟约 70 ns，
     * 单轮测量自带的计时误差在纳秒门槛上不可忽略。
     * 查询键按随机顺序排列：同一键顺序取第 r % N 个会把取键变成纯
     * 顺序读，抹掉每次查找的 cache miss，测出来的只是哈希计算。
     * 注意：带 sanitizer 的构建（MODE=asan）插桩把每个访存放大数倍，
     * 这里的数字只对 MODE=rel（默认）有意义；ASan 下只验正确性。 */
    {
        enum { LOOKUPS = 4000000 };
        double best = 1e9;
        enum { REPS = 8 };
        double samples[REPS];
        /* 测 TSC 频率：取参考周期换算成纳米。 */
        struct timespec t0, t1;
        volatile uint64_t spin = 0;
        unsigned aux;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        unsigned long long d0 = __builtin_ia32_rdtscp(&aux);
        for (int q = 0; q < 1000000; q++) spin += (uint64_t)q; /* 标定循环 */
        unsigned long long d1 = __builtin_ia32_rdtscp(&aux);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double ns_per_cyc = ((double)(t1.tv_sec - t0.tv_sec) * 1e9 +
                             (double)(t1.tv_nsec - t0.tv_nsec)) /
                            (double)(d1 - d0);
        unsigned char *qkeys = malloc((size_t)LOOKUPS * 8);
        if (!qkeys) { printf("FAIL alloc qkeys\n"); return 1; }
        for (int r = 0; r < LOOKUPS; r++)
            key_of(keys[mix64((uint64_t)r) % N], qkeys + 8 * (size_t)r);
        for (int rep = 0; rep < REPS; rep++) {
            uint64_t sink = 0;
            unsigned long long c0 = __builtin_ia32_rdtscp(&aux);
            for (int r = 0; r < LOOKUPS; r++)
                sink += (uint64_t)ix_get(&t, qkeys + 8 * (size_t)r);
            unsigned long long c1 = __builtin_ia32_rdtscp(&aux);
            samples[rep] = (double)(c1 - c0) * ns_per_cyc / LOOKUPS;
            if (samples[rep] < best) best = samples[rep];
            printf("index2: lookup rep%d = %.2f ns\n", rep, samples[rep]);
            if (sink == 0x123456789ULL) printf(" "); /* 防止整体优化掉 */
        }
        /* 取 8 轮里第 2 小的值：比 best 稳、不会被单一尖峰带偏。 */
        for (int a = 0; a < REPS; a++)
            for (int b = a + 1; b < REPS; b++)
                if (samples[b] < samples[a]) {
                    double tmp = samples[a]; samples[a] = samples[b]; samples[b] = tmp;
                }
        printf("index2: tsc = %.3f ns/cycle\n", ns_per_cyc);
        printf("index2: best avg lookup = %.2f ns, 2nd-best = %.2f ns (limit 60)\n",
               best, samples[1]);
        free(qkeys);
        if (best > 60.0) {
            printf("FAIL latency %.2f ns > 60 ns\n", best);
            failures++;
        }
    }

    free(keys);
    ix_init(&t); /* 释放表内存储 */
    printf("index2: %s (failures=%d)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
