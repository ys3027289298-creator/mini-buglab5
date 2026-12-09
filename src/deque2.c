#include "deque2.h"
void dq_init(dq_t *q) { q->lo = q->hi = 0; }
int dq_push_back(dq_t *q, int x) {
    if (q->hi - q->lo >= DQ) return 0;
    q->v[q->hi % DQ] = x; q->hi++; return 1;
}
int dq_push_front(dq_t *q, int x) {
    /* lo 减一之后可能变成负数，取模得到负下标 */
    if (q->hi - q->lo >= DQ) return 0;
    q->lo--; q->v[q->lo % DQ] = x; return 1;
}
int dq_pop_front(dq_t *q, int *out) {
    if (q->lo == q->hi) return 0;
    *out = q->v[q->lo % DQ]; q->lo++; return 1;
}
int dq_pop_back(dq_t *q, int *out) {
    if (q->lo == q->hi) return 0;
    q->hi--; *out = q->v[q->hi % DQ]; return 1;
}
