#include "pagesplit.h"

/* 长度前缀是本页内的 16 位小端值；超出本页剩余空间的记录视为坏记录，
 * 扫描到此为止，绝不跨页续读。 */
static int ps_record_fits(const unsigned char *page, size_t n, size_t o) {
    if (o + 2 > n) return 0;
    unsigned len = page[o] | (page[o + 1] << 8);
    return (size_t)len <= n - o - 2;
}

int ps_count(const unsigned char *page, size_t n) {
    size_t o = 0; int c = 0;
    while (o + 2 <= n && ps_record_fits(page, n, o)) { o += 2 + (page[o] | (page[o+1] << 8)); c++; }
    return c;
}

int ps_span(const unsigned char *page, size_t n, int i, size_t *from, size_t *to) {
    size_t o = 0; int c = 0;
    if (i < 0 || !from || !to) return 0;
    while (o + 2 <= n) {
        unsigned len = page[o] | (page[o+1] << 8);
        /* 长度前缀比本页剩余空间大：这条及之后的记录都不可解，报失败 */
        if ((size_t)len > n - o - 2) return -1;
        if (c == i) { *from = o + 2; *to = o + 2 + len; return 1; }
        o += 2 + len; c++;
    }
    return 0;
}
