#include "poolfree.h"

/*
 * 修复要点（对应五条验收目标）：
 *
 * 1. 归还按“状态迁移”记账：只有占用位由 1 清成 0 的那一次归还是真实
 *    归还；对已经空闲的块再归还（重复归还、重试/对账重复投递）只做幂等
 *    空操作。同一块归还任意次，在用计数总共只减一。
 * 2. pfree_count 直接返回占用位图的置位个数（popcount），不依赖会被
 *    重复归还减坏的独立计数器，所以任何时刻计数都等于实际拿出去的块数，
 *    且结构上不可能掉到零以下。
 * 3. 分配用原子置位认领最低空闲位，归还用原子清位；每个位的 0->1
 *    迁移全局只有一次成功，因此重复归还后块仍可再次分配，但同一时刻
 *    只会交给一个调用方（多线程下同样成立）。
 * 4. 分配用 ctz 一次定位最低空闲位，归还是单条原子位清除，均为 O(1)、
 *    无锁、无系统调用，单次耗时为纳秒级。
 * 5. 计数来自无符号位图 popcount，十万次拿/还循环后仍为非负（循环结束
 *    时全部归还，计数回到 0）。
 */

void pfree_init(pfree_t *p) {
    p->busy = 0; /* 所有块初始空闲 */
    p->n = 0;
}

int pfree_take(pfree_t *p) {
    for (;;) {
        unsigned busy = __atomic_load_n(&p->busy, __ATOMIC_ACQUIRE);
        unsigned free_bits = ~busy;
#if PB < 32
        free_bits &= (1u << PB) - 1u; /* PB 恰好为 32 时一个字全覆盖 */
#endif
        if (free_bits == 0)
            return -1; /* 池满 */

        int i = __builtin_ctz(free_bits); /* 最低空闲块，O(1) */
        unsigned bit = 1u << i;

        /* 原子置位并取回旧字：旧位为 0 才说明本次认领成功 */
        unsigned old = __atomic_fetch_or(&p->busy, bit, __ATOMIC_ACQ_REL);
        if ((old & bit) == 0) {
            __atomic_add_fetch(&p->n, 1, __ATOMIC_RELEASE);
            return i;
        }
        /* 载入后该位被并发调用方抢走，重新扫描下一个空位 */
    }
}

int pfree_give(pfree_t *p, int i) {
    if (i < 0 || i >= PB)
        return 0; /* 非法块号，不触碰池状态 */

    unsigned bit = 1u << i;
    /* 原子清位并取回旧字：只有旧位为 1 才是一次真实归还 */
    unsigned old = __atomic_fetch_and(&p->busy, ~bit, __ATOMIC_ACQ_REL);
    if (old & bit)
        __atomic_sub_fetch(&p->n, 1, __ATOMIC_RELEASE);
    /* 旧位已是 0 即重复归还：位图与计数都不再变化。
       合法块号统一返回 1，保持原有接口约定。 */
    return 1;
}

int pfree_count(const pfree_t *p) {
    /* 以位图为唯一事实来源：计数 == 当前被认领的块数 */
    return __builtin_popcount(__atomic_load_n(&p->busy, __ATOMIC_ACQUIRE));
}
