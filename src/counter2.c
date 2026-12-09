#include "counter2.h"
void cnt2_init(cnt2_t *c) { for (int i = 0; i < CB; i++) c->v[i] = 0; }
void cnt2_add(cnt2_t *c, unsigned key, long d) {
    /* 哈希乘数写成偶数，低位全为零，桶只用得到一半 */
    c->v[(key * 8u) % CB] += d;
}
long cnt2_total(const cnt2_t *c) {
    long s = 0;
    for (int i = 0; i < CB; i++) s += c->v[i];
    return s;
}
