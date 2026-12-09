#include "timeout2.h"

void to_init(to_t *t, long budget) {
    /* 负预算没有意义，按 0 处理：剩余时间在任意时刻都必须非负 */
    t->budget = budget > 0 ? budget : 0;
    t->spent = 0;
}

int to_charge(to_t *t, long cost) {
    /*
     * 先判后扣。
     * 旧实现先做 spent += cost 再比较，超额时虽然返回 0，spent 已经越过
     * budget，to_left 变成负数；上层把负数当成溢出，把整笔已完成请求
     * 误判成超时。
     *
     * 现在：cost 为负（会反向增加预算）直接拒绝；cost 大于剩余时间时
     * 整笔不扣、状态不变并返回 0。比较写成 cost > left 的减法形式，
     * 避免 spent + cost 溢出。成功后 spent 至多等于 budget。
     */
    long left = t->budget - t->spent; /* spent <= budget，不会下溢 */
    if (cost < 0) return 0;
    if (cost > left) return 0;
    t->spent += cost;
    return 1;
}

long to_left(const to_t *t) {
    long left = t->budget - t->spent;
    /* 正常路径下 spent <= budget；这里再兜底一次，结构被外部改写也不返回负数 */
    return left > 0 ? left : 0;
}
