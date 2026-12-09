/*
 * lru2_edge —— 边界与对抗性用例：
 *  - 全是 4096 倍数的键（弱哈希下全部撞同一桶）
 *  - 负键
 *  - 同键多次更新值
 *  - get 的 out=NULL 仅探测存在性
 *  - 容量 1 连续写入
 * 任一断言失败返回 1。
 */
#include <stdio.h>
#include "lru2.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("EDGE FAIL: %s\n", msg); failures++; } } while (0)

int main(void) {
    /* 1) 对抗哈希：键全是桶数 4096 的倍数，旧的乘法低位哈希会全撞桶 0。 */
    {
        static lru2_t l;
        lru2_init_cap(&l, 8);
        int keys[8] = {0, 4096, 8192, 12288, 16384, 20480, 24576, 28672};
        for (int i = 0; i < 8; i++) lru2_put(&l, keys[i], i);
        lru2_get(&l, keys[0], NULL);          /* 刷新第一个 */
        lru2_put(&l, 999999, 999);            /* 应淘汰 keys[1]（LRU 是 keys[1]） */
        int v = -1;
        CHECK(lru2_get(&l, keys[0], &v) == 1 && v == 0, "collision: hot key0 kept");
        CHECK(lru2_get(&l, keys[1], &v) == 0, "collision: LRU keys[1] evicted");
        CHECK(lru2_get(&l, keys[7], &v) == 1 && v == 7, "collision: newest key7 kept");
        CHECK(lru2_get(&l, 999999, &v) == 1 && v == 999, "collision: new key present");
    }

    /* 2) 负键支持。 */
    {
        static lru2_t l;
        lru2_init_cap(&l, 4);
        lru2_put(&l, -1, 100);
        lru2_put(&l, -2, 200);
        lru2_put(&l, -3, 300);
        lru2_put(&l, -4, 400);
        lru2_get(&l, -1, NULL);               /* -1 变 MRU */
        lru2_put(&l, -5, 500);                /* 淘汰 -2 */
        int v = 0;
        CHECK(lru2_get(&l, -2, &v) == 0, "negative: LRU -2 evicted");
        CHECK(lru2_get(&l, -1, &v) == 1 && v == 100, "negative: -1 kept with value");
        CHECK(lru2_get(&l, -5, &v) == 1 && v == 500, "negative: -5 present");
    }

    /* 3) 同键更新值，且更新会刷新 LRU。 */
    {
        static lru2_t l;
        lru2_init_cap(&l, 2);
        lru2_put(&l, 7, 1);
        lru2_put(&l, 8, 2);
        lru2_put(&l, 7, 3);                   /* 更新 7 并刷新 */
        lru2_put(&l, 9, 4);                   /* 容量 2：淘汰 8 */
        int v = 0;
        CHECK(lru2_get(&l, 7, &v) == 1 && v == 3, "update: latest value");
        CHECK(lru2_get(&l, 8, &v) == 0, "update: refreshed key7 protected, key8 evicted");
        CHECK(lru2_get(&l, 9, &v) == 1 && v == 4, "update: key9 present");
    }

    /* 4) out=NULL 的存在性探测不崩溃且刷新顺序。 */
    {
        static lru2_t l;
        lru2_init_cap(&l, 3);
        lru2_put(&l, 1, 1);
        lru2_put(&l, 2, 2);
        lru2_put(&l, 3, 3);
        CHECK(lru2_get(&l, 1, NULL) == 1, "null out: hit");
        CHECK(lru2_get(&l, 424242, NULL) == 0, "null out: miss");
        lru2_put(&l, 4, 4);                   /* 淘汰 2 */
        CHECK(lru2_get(&l, 2, NULL) == 0, "null out: LRU key2 evicted");
        CHECK(lru2_get(&l, 1, NULL) == 1, "null out: key1 kept");
    }

    /* 5) cap=1 连续写：永远只有最新键。 */
    {
        static lru2_t l;
        lru2_init_cap(&l, 1);
        for (int i = 0; i < 100; i++) lru2_put(&l, i, i);
        int v = -1;
        CHECK(lru2_size(&l) == 1, "cap1: size==1");
        CHECK(lru2_get(&l, 99, &v) == 1 && v == 99, "cap1: newest present");
        CHECK(lru2_get(&l, 0, &v) == 0, "cap1: oldest gone");
        lru2_clear(&l);
        CHECK(lru2_size(&l) == 0 && lru2_capacity(&l) == 1, "clear: empty but cap kept");
        CHECK(lru2_get(&l, 99, &v) == 0, "clear: everything gone");
    }

    /* 6) NULL 入参防御。 */
    CHECK(lru2_get(NULL, 1, NULL) == 0, "null cache get returns 0");
    lru2_put(NULL, 1, 1);                  /* 不应崩溃 */
    lru2_init(NULL);
    lru2_clear(NULL);

    if (failures == 0) {
        printf("LRU EDGE OK: all adversarial/boundary cases passed\n");
        return 0;
    }
    printf("LRU EDGE FAILED: %d check(s)\n", failures);
    return 1;
}
