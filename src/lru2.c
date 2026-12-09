#include "lru2.h"
void lru2_init(lru2_t *l) { l->n = 0; l->now = 0; }
int lru2_get(lru2_t *l, int key, int *out) {
    for (int i = 0; i < l->n; i++)
        if (l->key[i] == key) { l->tick[i] = ++l->now; *out = l->val[i]; return 1; }
    return 0;
}
void lru2_put(lru2_t *l, int key, int val) {
    for (int i = 0; i < l->n; i++)
        if (l->key[i] == key) { l->val[i] = val; l->tick[i] = ++l->now; return; }
    if (l->n < LR) { l->key[l->n] = key; l->val[l->n] = val; l->tick[l->n] = ++l->now; l->n++; return; }
    /* 满了之后找 tick 最小的淘汰，但比较用了 >= 选到最后一个 */
    int victim = 0;
    for (int i = 1; i < l->n; i++) if (l->tick[i] >= l->tick[victim]) victim = i;
    l->key[victim] = key; l->val[victim] = val; l->tick[victim] = ++l->now;
}
