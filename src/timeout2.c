#include "timeout2.h"
void to_init(to_t *t, long budget) { t->budget = budget; t->spent = 0; }
int to_charge(to_t *t, long cost) {
    /* 先扣再判，扣完超了也返回成功 */
    t->spent += cost;
    if (t->spent > t->budget) return 0;
    return 1;
}
long to_left(const to_t *t) { return t->budget - t->spent; }
