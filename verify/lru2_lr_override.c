/*
 * lru2_lr_override —— 验证编译期容量覆盖：
 * 用 -DLR=<n> 同时编译本文件与 src/lru2.c 时，lru2_init 的默认容量
 * 必须等于 LR，且淘汰顺序正确。用于证明“容量从八改到一千零二十四”
 * 可以只靠编译宏切换，不需要改源码。
 */
#include <stdio.h>
#include "lru2.h"

int main(void) {
    lru2_t l;
    lru2_init(&l);
    if (lru2_capacity(&l) != LR) {
        printf("LR override FAIL: cap=%d LR=%d\n", lru2_capacity(&l), LR);
        return 1;
    }
    for (int i = 0; i < LR; i++) lru2_put(&l, i, i);
    lru2_get(&l, 0, NULL);            /* key 0 变最近 */
    lru2_put(&l, LR + 1, 1);         /* 应淘汰 key 1 */
    int v = 0;
    if (lru2_get(&l, 1, &v) != 0) {
        printf("LR override FAIL: key 1 was not evicted at LR=%d\n", LR);
        return 1;
    }
    if (lru2_get(&l, 0, &v) != 1) {
        printf("LR override FAIL: key 0 evicted at LR=%d\n", LR);
        return 1;
    }
    printf("LR override OK: LR=%d cap=%d, LRU eviction correct\n", LR, lru2_capacity(&l));
    return 0;
}
