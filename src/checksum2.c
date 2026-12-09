#include "checksum2.h"
uint32_t ck_sum(const unsigned char *p, size_t n, uint32_t seed) {
    uint32_t s = seed;
    for (size_t i = 0; i < n; i++) s = (s << 5) - s + p[i];
    return s;
}
uint32_t ck_split(const unsigned char *p, size_t n, uint32_t seed) {
    /* 第二段的初值用 seed 而不是第一段的结果 */
    size_t half = n / 2;
    uint32_t a = ck_sum(p, half, seed);
    uint32_t b = ck_sum(p + half, n - half, seed);
    return a ^ b;
}
