#include "counter2.h"

/* 整数混合哈希：把 key 的所有位打散到低 log2(nb) 位，
 * 乘数全为奇数，连续键、等差键（含二幂步长）都不会让低位塌缩；
 * 纯函数，同键必然同桶。首轮右移 15 位而非 16 位，
 * 保证相邻小整数输入也能充分雪崩。 */
static unsigned cnt2_hash(unsigned x) {
    x += 0x9e3779b9u;
    x ^= x >> 15;
    x *= 0x85ebca6bu;
    x ^= x >> 13;
    x *= 0xc2b2ae35u;
    return x ^ (x >> 16);
}

/* 取模取桶：哈希输出已全位混合，取模对二幂与非二幂桶数都均匀；
 * nb 由初始化保证为正。 */
static int cnt2_bucket(const cnt2_t *c, unsigned key) {
    return (int)(cnt2_hash(key) % (unsigned)c->nb);
}

void cnt2_init(cnt2_t *c) { cnt2_init_n(c, CB); }

void cnt2_init_n(cnt2_t *c, int nb) {
    if (nb < 1 || nb > CB) nb = CB;
    c->nb = nb;
    for (int i = 0; i < CB; i++) c->v[i] = 0;
}

void cnt2_add(cnt2_t *c, unsigned key, long d) {
    c->v[cnt2_bucket(c, key)] += d;
}

long cnt2_total(const cnt2_t *c) {
    long s = 0;
    for (int i = 0; i < c->nb; i++) s += c->v[i];
    return s;
}

int cnt2_nb(const cnt2_t *c) { return c->nb; }
