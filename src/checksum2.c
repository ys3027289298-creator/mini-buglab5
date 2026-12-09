#include "checksum2.h"

/* 逐字节多项式累加：s <- s*31 + p[i]，uint32_t 自然回绕（等价模 2^32）。 */
uint32_t ck_sum(const unsigned char *p, size_t n, uint32_t seed) {
    uint32_t s = seed;
    for (size_t i = 0; i < n; i++) s = (s << 5) - s + p[i];
    return s;
}

/* 分段累加：把 n 拆成两段分别算再合并。
 * 分段只是把同一条左折叠在切点处断开：第一段的终态必须作为第二段的初值
 * （ck_sum(p + half, n - half, a)）。若第二段仍用原始 seed，或用异或
 * 合并两个独立结果，只有极少数巧合长度/数据能对上，非整段长度必错。 */
uint32_t ck_split(const unsigned char *p, size_t n, uint32_t seed) {
    size_t half = n / 2;
    uint32_t a = ck_sum(p, half, seed);
    return ck_sum(p + half, n - half, a);
}

/* 任意段数的分段累加：lens[i] 给出第 i 段长度（各段之和必须等于 n），
 * 每一段都以上一段的终态为初值，所以结果与一次性 ck_sum 完全相等。 */
uint32_t ck_segments(const unsigned char *p, size_t n, uint32_t seed,
                      const size_t *lens, unsigned k) {
    (void)n; /* 总长度由各段 lens 之和给出；保留 n 与其余接口形状一致 */
    uint32_t s = seed;
    size_t off = 0;
    for (unsigned i = 0; i < k; i++) {
        s = ck_sum(p + off, lens[i], s);
        off += lens[i];
    }
    return s;
}

/* 把 n 尽量均匀地切成 parts 段（切点 i*n/parts），再逐段接续折叠。
 * parts == 2 时切点就是 n/2，与 ck_split 的切法完全一致。 */
uint32_t ck_split_n(const unsigned char *p, size_t n, uint32_t seed,
                    unsigned parts) {
    if (parts == 0) return ck_sum(p, n, seed);
    uint32_t s = seed;
    size_t prev = 0;
    for (unsigned i = 1; i <= parts; i++) {
        size_t cur = (size_t)((unsigned long long)i * n / parts);
        s = ck_sum(p + prev, cur - prev, s);
        prev = cur;
    }
    return s;
}
