#include <stdio.h>
#include "lru2.h"

/* 仓库自带 LRU 测试。
 * 复现容量写满拐点的场景：填满 8 条后反复访问 key 0，再插入新键 99，
 * 被换出去的必须是最久没动过的 key 1；刚被访问的 key 0 必须仍在。 */
static int check_canonical(void) {
    static lru2_t l;
    lru2_init(&l);
    for (int i = 0; i < 8; i++) lru2_put(&l, i, i * 10);

    int v = -1;
    if (!lru2_get(&l, 0, &v) || v != 0) {
        printf("lru2 FAIL: get(0) before eviction should hit val=0, got hit=%d val=%d\n",
               lru2_get(&l, 0, &v), v);
        return 1;
    }
    lru2_put(&l, 99, 990);         /* 应淘汰 1 */

    int v0 = -1, v1 = -1, v99 = -1;
    int g0 = lru2_get(&l, 0, &v0);
    int g1 = lru2_get(&l, 1, &v1);
    int g99 = lru2_get(&l, 99, &v99);
    printf("lru2: get0=%d get1=%d (1 should be evicted)\n", g0, g1);

    if (g0 != 1 || v0 != 0) {
        printf("lru2 FAIL: recently used key 0 was evicted (get0=%d val=%d)\n", g0, v0);
        return 1;
    }
    if (g1 != 0) {
        printf("lru2 FAIL: LRU key 1 survived (get1=%d val=%d)\n", g1, v1);
        return 1;
    }
    if (g99 != 1 || v99 != 990) {
        printf("lru2 FAIL: new key 99 missing (get99=%d val=%d)\n", g99, v99);
        return 1;
    }
    /* 只应淘汰 key 1，其余初始键 2..7 都还在。 */
    for (int i = 2; i < 8; i++) {
        int vi = -1;
        if (!lru2_get(&l, i, &vi) || vi != i * 10) {
            printf("lru2 FAIL: key %d lost after one eviction (hit=%d val=%d)\n", i,
                   lru2_get(&l, i, &vi), vi);
            return 1;
        }
    }
    return 0;
}

/* 运行期容量接口在端点 1 与 1024 上的基本行为。 */
static int check_capacity_endpoints(void) {
    static lru2_t l;

    lru2_init_cap(&l, 1);
    lru2_put(&l, 11, 1);
    lru2_put(&l, 22, 2);          /* 容量 1：每次新插入都淘汰旧条目 */
    int v = -1;
    if (lru2_get(&l, 11, &v) != 0 || lru2_get(&l, 22, &v) != 1 || v != 2) {
        printf("lru2 FAIL: cap=1 eviction semantics broken\n");
        return 1;
    }

    lru2_init_cap(&l, 1024);
    for (int i = 0; i < 1024; i++) lru2_put(&l, i, i);
    if (lru2_size(&l) != 1024 || lru2_capacity(&l) != 1024) {
        printf("lru2 FAIL: cap=1024 size=%d cap=%d\n", lru2_size(&l), lru2_capacity(&l));
        return 1;
    }
    lru2_get(&l, 0, &v);          /* 刷新 key 0 */
    lru2_put(&l, 1024, 1024);     /* 应淘汰 key 1 */
    if (lru2_get(&l, 1, &v) != 0 || lru2_get(&l, 0, &v) != 1 || v != 0) {
        printf("lru2 FAIL: cap=1024 LRU eviction wrong\n");
        return 1;
    }
    return 0;
}

int main(void) {
    if (check_canonical() != 0) return 1;
    if (check_capacity_endpoints() != 0) return 1;
    printf("lru2 smoke OK: LRU eviction correct at cap 8/1/1024\n");
    return 0;
}
