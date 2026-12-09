#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pagesplit.h"

/* 独立参考实现：本页内按长度前缀切分，越界前缀截止。 */
static int ref_count(const unsigned char *page, size_t n) {
    size_t o = 0; int c = 0;
    while (o + 2 <= n) {
        unsigned len = page[o] | ((unsigned)page[o + 1] << 8);
        if (len > n - o - 2) break;
        o += 2 + len; c++;
    }
    return c;
}

static unsigned long rng_state = 0x9e3779b9u;
static unsigned rnd(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return (unsigned)rng_state;
}

#define PAGE_CAP 65536
static unsigned char page_a[PAGE_CAP], page_b[PAGE_CAP];

/* 生成一页随机长度前缀。overflow 为真时保证页尾出现一条长度前缀
 * 大于本页剩余空间的坏记录（放在至少一条好记录之后，页首保持合法）。
 * 每条载荷写入 (偏移 + 记录序号) 供自校验。返回好记录条数。 */
static int gen_page(unsigned char *p, size_t n, int overflow) {
    memset(p, 0, n);
    size_t o = 0; int idx = 0;
    while (o + 2 <= n) {
        size_t room = n - o - 2;
        unsigned len;
        if (overflow) {
            /* 留不出两条前缀以上的空间时就地写一条越界前缀收尾 */
            if (room < 2) {
                len = (unsigned)room + 1;
                p[o] = (unsigned char)(len & 0xFF);
                p[o + 1] = (unsigned char)(len >> 8);
                return idx;
            }
            unsigned lim = (unsigned)(room - 2);   /* 保证本条后仍留两条前缀位 */
            len = lim ? (unsigned)(rnd() % (lim + 1)) : 0;
        } else {
            len = room ? (unsigned)(rnd() % (room + 1)) : 0;
        }
        p[o] = (unsigned char)(len & 0xFF);
        p[o + 1] = (unsigned char)(len >> 8);
        for (size_t k = o + 2; k < o + 2 + len; k++)
            p[k] = (unsigned char)(k + idx);
        o += 2 + len; idx++;
        if (overflow && idx >= 2 && rnd() % 3 == 0) {
            size_t r = n - o - 2;
            unsigned long bl = (unsigned long)r + 1 + rnd() % 1000;  /* 越界前缀 */
            if (bl > 0xFFFF) bl = 0xFFFF;
            if (bl > r) {                            /* 确实超出本页 */
                p[o] = (unsigned char)(bl & 0xFF);
                p[o + 1] = (unsigned char)(bl >> 8);
                return idx;
            }
        }
    }
    return idx;
}

/* 检查一页：条数与参考一致；每条落在本页内、长度前缀自洽、载荷自校验。 */
static int check_page(const unsigned char *p, size_t n) {
    int want = ref_count(p, n);
    if (ps_count(p, n) != want) return 1;
    for (int i = 0; i < want; i++) {
        size_t f = 0, t = 0;
        if (ps_span(p, n, i, &f, &t) != 1) return 2;
        if (f > t || t > n) return 3;               /* 读到页外 */
        size_t o = f - 2;
        unsigned len = p[o] | ((unsigned)p[o + 1] << 8);
        if (len != t - f) return 4;
        for (size_t k = f; k < t; k++)
            if (p[k] != (unsigned char)(k + i)) return 5;   /* 内容/页错位 */
    }
    return 0;
}

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(void) {
    int fails = 0;
    size_t f = 0, t = 0;

    /* 1. 长度前缀超出本页剩余空间：报失败，不跨页 */
    unsigned char bad[16];
    memset(bad, 0, sizeof bad);
    bad[0] = 4;                                      /* 一条 4 字节 */
    bad[6] = 200;                                    /* 声明 200，页只有 16 */
    if (ps_count(bad, 16) != 1) { printf("FAIL: bad count\n"); fails++; }
    if (ps_span(bad, 16, 1, &f, &t) != -1) { printf("FAIL: overflow span != -1\n"); fails++; }
    if (ps_span(bad, 16, 2, &f, &t) != -1) { printf("FAIL: beyond overflow != -1\n"); fails++; }
    if (ps_span(bad, 16, 0, &f, &t) != 1 || f != 2 || t != 6) { printf("FAIL: first span\n"); fails++; }

    /* 2. 两页拼接：页 1 恰好读完不跨页；页 2 首条从页首起 */
    unsigned char two[64];
    memset(two, 0, sizeof two);
    two[0] = 8;                                      /* 页 1：两条 2+8，恰好 20 */
    two[10] = 8;
    two[20] = 6;                                     /* 页 2 首条 */
    if (ps_span(two, 20, 1, &f, &t) != 1 || f != 12 || t != 20) { printf("FAIL: page1 echo\n"); fails++; }
    if (ps_span(two, 20, 2, &f, &t) != 0) { printf("FAIL: page1 not clean eof\n"); fails++; }
    if (ps_span(two + 20, 20, 0, &f, &t) != 1 || f != 2 || t != 8) {
        printf("FAIL: page2 first not at head f=%zu t=%zu\n", f, t); fails++;
    }

    /* 2b. 页 1 尾部声明越界：仍不得跨页去读页 2，页 2 首条不受影响 */
    two[10] = 6;                                     /* 页 1 第二条 2+6，止于 18 */
    two[18] = 40;                                    /* 页 1 末尾声明 40，超出 0 剩余 */
    if (ps_span(two, 20, 1, &f, &t) != 1 || f != 12 || t != 18) { printf("FAIL: page1 rec1\n"); fails++; }
    if (ps_span(two, 20, 2, &f, &t) != -1) { printf("FAIL: page1 overrun not -1\n"); fails++; }
    if (ps_span(two + 20, 20, 0, &f, &t) != 1 || f != 2 || t != 8) {
        printf("FAIL: page2 head shifted after page1 overrun\n"); fails++;
    }

    /* 3. 一百万页随机长度前缀：无跨页错位、无页外读 */
    for (int iter = 0; iter < 1000000; iter++) {
        size_t n = 8 + (size_t)(rnd() % 1016);       /* 8..1023 */
        int overflow = (iter % 300 == 0);            /* 每约三百页一页坏页 */
        int good = gen_page(page_a, n, overflow);
        if (check_page(page_a, n)) { printf("FAIL: page check iter=%d\n", iter); fails++; break; }
        if (ps_count(page_a, n) != good) { printf("FAIL: count mismatch iter=%d\n", iter); fails++; break; }
        if (overflow && ps_span(page_a, n, good, &f, &t) != -1) {
            printf("FAIL: overflow not reported iter=%d\n", iter); fails++; break;   /* 坏前缀 */
        }
        /* 页首记录始终从页首起 */
        if (good > 0 && (ps_span(page_a, n, 0, &f, &t) != 1 || f != 2)) {
            printf("FAIL: first record not at head iter=%d\n", iter); fails++; break;
        }
        /* 第二页首条必须落在 page_b 页首 */
        size_t n2 = 8 + (size_t)(rnd() % 1016);
        int good2 = gen_page(page_b, n2, 0);
        if (good2 > 0 && (ps_span(page_b, n2, 0, &f, &t) != 1 || f != 2 || t > n2)) {
            printf("FAIL: page2 head iter=%d\n", iter); fails++; break;
        }
    }

    /* 4. 单页解析 P99 <= 3us，P99.9 <= 12us（4KB 满页） */
    {
        size_t pn = 4096;
        int good = gen_page(page_a, pn, 0);
        if (good <= 0) { printf("FAIL: perf page empty\n"); return 1; }
        int reps = 8;
        #define SAMPLES 200000
        static double s[SAMPLES];
        for (int k = 0; k < SAMPLES; k++) {
            double t0 = now_sec();
            int c = 0;
            for (int j = 0; j < reps; j++) c += ps_count(page_a, pn);
            s[k] = (now_sec() - t0) / reps * 1e6;    /* 微秒/页 */
            if (c <= 0) { printf("FAIL: perf count zero\n"); return 1; }
        }
        qsort(s, SAMPLES, sizeof s[0], cmp_double);
        double p99 = s[(size_t)(SAMPLES * 0.99)];
        double p999 = s[(size_t)(SAMPLES * 0.999)];
        printf("pagesplit: p99=%.3fus p99.9=%.3fus\n", p99, p999);
        if (p99 > 3.0) { printf("FAIL: p99 %.3f > 3\n", p99); fails++; }
        if (p999 > 12.0) { printf("FAIL: p99.9 %.3f > 12\n", p999); fails++; }
    }

    printf("pagesplit: %s\n", fails ? "FAILED" : "ok");
    return fails ? 1 : 0;
}
