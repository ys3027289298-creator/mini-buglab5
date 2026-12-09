#include "backoff.h"
void bo_init(bo_t *b, long base, long cap) { b->base = base; b->cap = cap; b->cur = 0; }
long bo_next(bo_t *b) {
    /* 首次返回 base，之后每次乘二；但没判溢出 */
    if (b->cur == 0) b->cur = b->base;
    else b->cur *= 2;
    if (b->cur > b->cap) b->cur = b->cap;
    return b->cur;
}
