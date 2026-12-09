#include <stdio.h>
#include "lru2.h"
int main(void) {
    static lru2_t l;
    lru2_init(&l);
    for (int i = 0; i < 8; i++) lru2_put(&l, i, i * 10);
    int v = 0;
    lru2_get(&l, 0, &v);           /* 0 变最近 */
    lru2_put(&l, 99, 990);         /* 应淘汰 1 */
    printf("lru2: get0=%d get1=%d (1 should be evicted)\n",
           lru2_get(&l, 0, &v), lru2_get(&l, 1, &v));
    return 0;
}
