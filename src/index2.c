#include "index2.h"
#include <stdlib.h>
#include <string.h>

/*
 * 开放寻址哈希表，线性探测。
 *
 * 键是定长八字节，按 64 位整数整体参与比较 —— 不用 strcpy/strcmp，
 * 键里任何位置的零字节都不会截断，也不会把两个键认成同一个。
 *
 * 槽里直接放完整键、值和占用标记（16 字节）：一次探测读到的缓存行
 * 就够判定，命中时不再追指针，所以单次查询只有一次内存访问。
 */
#define IX_MIN_CAP 64
#define IX_MAGIC 0x6978320073676c61ULL /* "ix2\0gla"，仅内部使用 */

/* splitmix64 终混：把连续、低位稀疏的键打散到高位。
 * always_inline：调用方单独编译时也保证不产生函数调用开销。 */
static inline __attribute__((always_inline)) uint64_t ix_mix(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

/* 定长八字节键按原样取 64 位，零字节不截断。
 * 用 memcpy：在任何优化级别下都编译成单条 8 字节加载，
 * 且不引入未对齐访问或严格别名问题。 */
static inline __attribute__((always_inline)) uint64_t ix_key64(const unsigned char *key) {
    uint64_t v;
    memcpy(&v, key, 8);
    return v;
}

void ix_init(ixt_t *t) {
    if (!t) return;
    free(t->slots);
    t->slots = NULL;
    t->cap = 0;
    t->n = 0;
    t->magic = IX_MAGIC;
    for (int i = 0; i < IX; i++) t->e[i].used = 0;
}

/* 把槽扩容到 newcap 并把已有条目重放进去。 */
static int ix_grow(ixt_t *t, size_t newcap) {
    ixslot_t *ns = (ixslot_t *)calloc(newcap, sizeof *ns);
    if (!ns) return 0;
    size_t mask = newcap - 1;
    size_t oldcap = t->cap;
    for (size_t i = 0; i < oldcap; i++) {
        ixslot_t e = t->slots[i];
        if (!e.used) continue;
        size_t j = (size_t)ix_mix(e.key) & mask;
        while (ns[j].used) j = (j + 1) & mask;
        ns[j] = e;
    }
    free(t->slots);
    t->slots = ns;
    t->cap = newcap;
    return 1;
}

/* 找到键所在槽的序号，没有返回 -1。 */
static long ix_find(const ixt_t *t, uint64_t k) {
    size_t mask = t->cap - 1;
    size_t j = (size_t)ix_mix(k) & mask;
    const ixslot_t *s = t->slots;
    for (;;) {
        if (!s[j].used) return -1;
        if (s[j].key == k) return (long)j;
        j = (j + 1) & mask;
    }
}

int ix_put(ixt_t *t, const unsigned char *key, int idx) {
    if (!t || t->magic != IX_MAGIC || !key) return 0;
    if (!t->slots && !ix_grow(t, IX_MIN_CAP)) return 0;

    uint64_t k = ix_key64(key);

    /* 同一个键重复插入：不新增条目，保留先前的值，
     * 于是重复插入后查到的值与第一次一致（去重场景保留首次出现的条目）。 */
    if (ix_find(t, k) >= 0) return 1;

    /* 负载不超过一半，探测链短且查找必然在空槽终止。 */
    if ((size_t)t->n >= t->cap / 2) {
        if (!ix_grow(t, t->cap * 2)) return 0;
    }

    size_t mask = t->cap - 1;
    size_t j = (size_t)ix_mix(k) & mask;
    while (t->slots[j].used) j = (j + 1) & mask;
    t->slots[j].key = k;
    t->slots[j].idx = idx;
    t->slots[j].used = 1;
    t->n++;
    return 1;
}

int ix_get(const ixt_t *t, const unsigned char *key) {
    if (!t || t->magic != IX_MAGIC || !t->slots || !key) return -1;
    uint64_t k = ix_key64(key);
    size_t mask = t->cap - 1;
    size_t j = (size_t)ix_mix(k) & mask;
    const ixslot_t *s = t->slots;
    for (;;) {
        if (!s[j].used) return -1;      /* 空槽：键一定不在表里 */
        if (s[j].key == k) return s[j].idx; /* 完整八字节全等，零字节也区分 */
        j = (j + 1) & mask;
    }
}
