#include <stddef.h>
/*
 * 超时上下文：给定预算，逐次扣减。
 *
 * 语义：预算与已消耗量都以同一时间单位（毫秒）计。
 *   to_init  初始化预算；负预算按 0 处理，保证剩余时间一开始就非负。
 *   to_charge 尝试扣减 cost：只有 cost >= 0 且 cost <= 剩余时间时才成功。
 *             成功时 spent 累加 cost 并返回 1；否则整笔拒绝、状态不变并返回 0，
 *             因此剩余时间不会因一次超额扣减而变成负数。
 *   to_left  返回 budget - spent（始终可读且非负），供上层判断是否继续。
 */
typedef struct { long budget; long spent; } to_t;
void to_init(to_t *t, long budget);
int  to_charge(to_t *t, long cost);
long to_left(const to_t *t);
