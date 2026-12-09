#include "deque2.h"

/* 逻辑坐标 lo/hi 可以越过 0（前端持续前推后 lo 会变成负数），而 C 的
 * 有符号 % 向零截断：-1 % DQ == -1，直接当下标会写到 v[] 之外。这里把
 * 余数归一化到 [0, DQ)，两端才能落在同一个环上。 */
static inline int dq_slot(int pos) {
    int s = pos % DQ;
    return s < 0 ? s + DQ : s;
}

void dq_init(dq_t *q) { q->lo = q->hi = 0; }
int dq_push_back(dq_t *q, int x) {
    if (q->hi - q->lo >= DQ) return 0;
    q->v[dq_slot(q->hi)] = x; q->hi++; return 1;
}
int dq_push_front(dq_t *q, int x) {
    /* 先判满再动 lo：满队列返回失败且不改变任何元素。 */
    if (q->hi - q->lo >= DQ) return 0;
    q->lo--; q->v[dq_slot(q->lo)] = x; return 1;
}
int dq_pop_front(dq_t *q, int *out) {
    if (q->lo == q->hi) return 0;
    *out = q->v[dq_slot(q->lo)]; q->lo++; return 1;
}
int dq_pop_back(dq_t *q, int *out) {
    if (q->lo == q->hi) return 0;
    q->hi--; *out = q->v[dq_slot(q->hi)]; return 1;
}
