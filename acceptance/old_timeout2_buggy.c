/*
 * 负面对照：修复前的 timeout2 实现，仅用于验收脚本证明八道门能抓住原缺陷。
 * 不要链接进正式构建。
 */
#include "timeout2.h"

void to_init(to_t *t, long budget) { t->budget = budget; t->spent = 0; }

int to_charge(to_t *t, long cost) {
    /* 缺陷：先扣再判，超额时 spent 越过 budget，剩余时间变负 */
    t->spent += cost;
    if (t->spent > t->budget) return 0;
    return 1;
}

long to_left(const to_t *t) { return t->budget - t->spent; }
