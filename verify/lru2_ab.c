/*
 * lru2_ab —— 题目叙述的拐点负载，只使用历史 API（lru2_init/get/put，
 * 容量由头文件里的 LR 决定，两边都是 8）。
 * 同一份负载分别链接修复后的 src/lru2.c 与 git 基线里带 >= 缺陷的
 * 旧实现，对比命中率随轮次的变化。命中率 >= 0.85 时退出码 0，否则 2。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include "lru2.h"

#define ROUNDS 20000
#define BLOCK 2000
#define HOT   4

int main(void) {
    lru2_t l;
    lru2_init(&l);
    for (int i = 0; i < 8; i++) lru2_put(&l, i, i * 10);

    long hits = 0, gets = 0;
    for (int r = 0; r < ROUNDS; r++) {
        long bh = 0, bg = 0;
        for (int k = 0; k < HOT; k++) {
            int v = 0;
            bg++;
            bh += lru2_get(&l, k, &v);
        }
        lru2_put(&l, 100000 + r, r);
        hits += bh;
        gets += bg;
        if ((r + 1) % BLOCK == 0) {
            printf("  block %5d-%5d: block hitrate=%.3f  cumulative=%.3f\n",
                   r + 1 - BLOCK, r + 1, (double)bh / (double)bg,
                   (double)hits / (double)gets);
        }
    }
    double hr = (double)hits / (double)gets;
    printf("FINAL hitrate=%.4f (%ld/%ld gets)\n", hr, hits, gets);
    return hr >= 0.85 ? 0 : 2;
}
