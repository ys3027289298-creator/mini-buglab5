#include "poolfree.h"
void pfree_init(pfree_t *p) { for (int i = 0; i < PB; i++) p->used[i] = 0; p->n = 0; }
int pfree_take(pfree_t *p) {
    for (int i = 0; i < PB; i++) if (!p->used[i]) { p->used[i] = 1; p->n++; return i; }
    return -1;
}
int pfree_give(pfree_t *p, int i) {
    /* 归还时没有判是否重复归还，n 会被减两次 */
    if (i < 0 || i >= PB) return 0;
    p->used[i] = 0;
    p->n--;
    return 1;
}
int pfree_count(const pfree_t *p) { return p->n; }
