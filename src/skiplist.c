#include "skiplist.h"

/* xorshift32：无全局状态、无 libc rand 的锁与平台差异，表私有可复现。 */
static uint32_t rng_next(slist_t *s) {
    uint32_t x = s->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->rng = x;
    return x;
}

/*
 * 随机层数：p = 1/2。每上升一层需要一次抛硬币为正（概率 1/2），
 * 即 P(level = k) = 2^-k（k < SLLV），并以 SLLV 封顶。
 * 用一次随机数的连续二进制位决定，各位相互独立，单层提升概率严格 1/2；
 * SLLV=21 最多消耗 21 位，单个 32 位随机数足够。
 */
static int random_level(slist_t *s) {
    int lvl = 1;
    uint32_t bits = rng_next(s);
    while (lvl < SLLV && (bits & 1u)) {
        lvl++;
        bits >>= 1;
    }
    return lvl;
}

void slist_init(slist_t *s) {
    s->used = 0;
    s->level = 0;
    s->rng = 0x12345678u;
    for (int i = 0; i < SLLV; i++) s->head[i] = -1;
}

/*
 * 分层查找：从当前最高层起，沿该层前进直到下一个键 >= key，降一层继续，
 * 第 0 层命中即存在。步数按标准跳表口径计为沿指针访问的节点数
 * （forward 指针跳跃次数；层间下降不访问新节点，不计步），写入 *steps。
 */
static int search(const slist_t *s, int key, int *steps) {
    int hops = 0;
    int cur = -1;
    for (int l = s->level - 1; l >= 0; l--) {
        int nx = (cur < 0) ? s->head[l] : s->n[cur].next[l];
        while (nx >= 0 && s->n[nx].key < key) {
            cur = nx;
            nx = s->n[cur].next[l];
            hops++;
        }
    }
    int hit = (cur < 0 ? s->head[0] : s->n[cur].next[0]);
    if (steps) *steps = hops;
    return (hit >= 0 && s->n[hit].key == key) ? 1 : 0;
}

int slist_put(slist_t *s, int key) {
    if (s->used >= SL) return 0;

    int update[SLLV];       /* 每层上最后一个 key 小于待插键的节点 */
    int cur = -1;
    for (int l = s->level - 1; l >= 0; l--) {
        int nx = (cur < 0) ? s->head[l] : s->n[cur].next[l];
        while (nx >= 0 && s->n[nx].key < key) {
            cur = nx;
            nx = s->n[cur].next[l];
        }
        update[l] = cur;
    }
    /* 第 0 层后继若键相同则为重复键，跳过。 */
    int nxt0 = (cur < 0) ? s->head[0] : s->n[cur].next[0];
    if (nxt0 >= 0 && s->n[nxt0].key == key) return 0;

    int id = s->used++;
    int lvl = random_level(s);
    int old_level = s->level;
    s->lvl[id] = (unsigned char)lvl;
    s->n[id].key = key;
    for (int l = 0; l < SLLV; l++) s->n[id].next[l] = -1;

    /* 新层数高于旧最高层：这些层没有前置节点，头节点直接接到新节点。 */
    for (int l = old_level; l < lvl; l++) {
        s->n[id].next[l] = s->head[l];
        s->head[l] = id;
        update[l] = -1;
    }
    if (lvl > s->level) s->level = lvl;

    /* 在 0..min(lvl,旧最高层)-1 各层把新节点串进前驱与后继之间。 */
    int top = lvl < old_level ? lvl : old_level;
    for (int l = 0; l < top; l++) {
        int prev = update[l];
        if (prev < 0) {
            s->n[id].next[l] = s->head[l];
            s->head[l] = id;
        } else {
            s->n[id].next[l] = s->n[prev].next[l];
            s->n[prev].next[l] = id;
        }
    }
    return 1;
}

int slist_has(const slist_t *s, int key) {
    return search(s, key, NULL);
}

int slist_has_steps(const slist_t *s, int key, int *steps) {
    return search(s, key, steps);
}

int slist_node_level(const slist_t *s, int idx) {
    if (idx < 0 || idx >= s->used) return 0;
    return (int)s->lvl[idx];
}
