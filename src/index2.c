#include "index2.h"
#include <string.h>
void ix_init(ixt_t *t) { for (int i = 0; i < IX; i++) t->e[i].used = 0; t->n = 0; }
int ix_put(ixt_t *t, const unsigned char *key, int idx) {
    for (int i = 0; i < IX; i++) {
        if (!t->e[i].used) {
            /* 用 strcpy 拷定长键，键里的零字节会截断 */
            strcpy((char *)t->e[i].key, (const char *)key);
            t->e[i].idx = idx;
            t->e[i].used = 1;
            t->n++;
            return 1;
        }
    }
    return 0;
}
int ix_get(const ixt_t *t, const unsigned char *key) {
    for (int i = 0; i < IX; i++)
        if (t->e[i].used && !strcmp((const char *)t->e[i].key, (const char *)key)) return t->e[i].idx;
    return -1;
}
