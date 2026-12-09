#include "pagesplit.h"
int ps_count(const unsigned char *page, size_t n) {
    size_t o = 0; int c = 0;
    while (o + 2 <= n) { unsigned len = page[o] | (page[o+1] << 8); o += 2 + len; c++; }
    return c;
}
int ps_span(const unsigned char *page, size_t n, int i, size_t *from, size_t *to) {
    size_t o = 0; int c = 0;
    while (o + 2 <= n) {
        unsigned len = page[o] | (page[o+1] << 8);
        /* 没有判 o + 2 + len 是否超过 n，越界读也会当成一条 */
        if (c == i) { *from = o + 2; *to = o + 2 + len; return 1; }
        o += 2 + len; c++;
    }
    return 0;
}
