#include "skiplist.h"
void slist_init(slist_t *s) {
    s->used = 0;
    for (int i = 0; i < 3; i++) s->head[i] = -1;
}
int slist_put(slist_t *s, int key) {
    if (s->used >= SL) return 0;
    int id = s->used++;
    s->n[id].key = key;
    for (int i = 0; i < 3; i++) s->n[id].next[i] = -1;
    /* 只挂第零层，其它层不挂 */
    s->n[id].next[0] = s->head[0];
    s->head[0] = id;
    return 1;
}
int slist_has(const slist_t *s, int key) {
    for (int i = s->head[0]; i >= 0; i = s->n[i].next[0]) if (s->n[i].key == key) return 1;
    return 0;
}
