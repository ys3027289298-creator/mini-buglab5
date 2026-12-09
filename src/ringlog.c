#include "ringlog.h"
void rlog_init(rlog_t *l) { l->w = l->r = l->lost = 0; }
void rlog_write(rlog_t *l, int x) {
    l->v[l->w % RL] = x;
    l->w++;
    /* 覆盖发生时没有把读指针推上去，读端会读到已被覆盖的位置 */
    if (l->w - l->r > RL) l->lost++;
}
int rlog_read(rlog_t *l, int *out) {
    if (l->r == l->w) return 0;
    *out = l->v[l->r % RL];
    l->r++;
    return 1;
}
unsigned rlog_lost(const rlog_t *l) { return l->lost; }
