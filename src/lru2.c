#include "lru2.h"

#include <stddef.h>
#include <stdint.h>

/* 整数键的 32 位混合哈希（MurmurHash3 finalizer 变体）。
 * 顺序键、等距键与取模模式都能打散到桶上，避免哈希链退化成线性扫描。 */
static inline unsigned lru2_hash(int key) {
    uint32_t x = (uint32_t)key;
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return (unsigned)(x & (uint32_t)(LRU2_BUCKETS - 1));
}

void lru2_init_cap(lru2_t *l, int cap) {
    if (l == NULL) return;
    if (cap < 1) cap = 1;
    if (cap > LRU2_SLOTS) cap = LRU2_SLOTS;

    l->cap = cap;
    l->n = 0;
    l->mru = -1;
    l->lru = -1;
    l->now = 0;
    for (int i = 0; i < LRU2_BUCKETS; i++) l->bucket[i] = -1;
    /* q_* 与 h_next 只在槽位被占用时写入，无需整体初始化。 */
}

void lru2_init(lru2_t *l) {
    lru2_init_cap(l, LR);
}

void lru2_clear(lru2_t *l) {
    if (l == NULL) return;
    l->n = 0;
    l->mru = -1;
    l->lru = -1;
    l->now = 0;
    for (int i = 0; i < LRU2_BUCKETS; i++) l->bucket[i] = -1;
}

int lru2_size(const lru2_t *l) {
    return l != NULL ? l->n : 0;
}

int lru2_capacity(const lru2_t *l) {
    return l != NULL ? l->cap : 0;
}

int lru2_lru_key(const lru2_t *l) {
    return (l != NULL && l->lru >= 0) ? l->key[l->lru] : 0;
}

/* 在哈希链上找键，返回槽位；找不到返回 -1。hb 非空时回传键所在桶号。 */
static inline int lru2_find(const lru2_t *l, int key, unsigned *hb) {
    unsigned b = lru2_hash(key);
    if (hb != NULL) *hb = b;
    for (int s = l->bucket[b]; s != -1; s = l->h_next[s]) {
        if (l->key[s] == key) return s;
    }
    return -1;
}

/* 把节点 s 从 LRU 双向链表摘下。 */
static inline void lru2_q_unlink(lru2_t *l, int s) {
    int newer = l->q_newer[s];   /* 更新的一侧 */
    int older = l->q_older[s];   /* 更旧的一侧 */
    if (newer != -1) l->q_older[newer] = older;
    else l->mru = older;        /* s 原本是链表头（MRU） */
    if (older != -1) l->q_newer[older] = newer;
    else l->lru = newer;         /* s 原本是链表尾（LRU） */
}

/* 把节点 s 放到链表头（最近使用）。 */
static inline void lru2_q_push_front(lru2_t *l, int s) {
    l->q_newer[s] = -1;
    l->q_older[s] = l->mru;
    if (l->mru != -1) l->q_newer[l->mru] = s;
    else l->lru = s;             /* 空表时头也是尾 */
    l->mru = s;
}

int lru2_get(lru2_t *l, int key, int *out) {
    if (l == NULL) return 0;
    int s = lru2_find(l, key, NULL);
    if (s < 0) return 0;
    if (out != NULL) *out = l->val[s];
    lru2_q_unlink(l, s);
    lru2_q_push_front(l, s);
    l->now++;
    return 1;
}

void lru2_put(lru2_t *l, int key, int val) {
    if (l == NULL) return;

    unsigned b;
    int s = lru2_find(l, key, &b);
    if (s >= 0) {
        /* 已存在：更新值并刷新为最近使用。 */
        l->val[s] = val;
        lru2_q_unlink(l, s);
        lru2_q_push_front(l, s);
        l->now++;
        return;
    }

    int slot;
    if (l->n < l->cap) {
        /* 未满：顺序取用新槽。 */
        slot = l->n++;
    } else {
        /* 已满：淘汰链表尾，即最久未用条目。 */
        slot = l->lru;

        /* 把受害槽从它自己的哈希链上摘除。 */
        unsigned vb = lru2_hash(l->key[slot]);
        int prev = -1;
        int cur = l->bucket[vb];
        while (cur != slot) {
            prev = cur;
            cur = l->h_next[cur];
        }
        if (prev == -1) l->bucket[vb] = l->h_next[slot];
        else l->h_next[prev] = l->h_next[slot];

        lru2_q_unlink(l, slot);
    }

    /* 写入新条目并挂到新键的哈希桶与 LRU 表头。 */
    l->key[slot] = key;
    l->val[slot] = val;
    l->h_next[slot] = l->bucket[b];
    l->bucket[b] = slot;
    lru2_q_push_front(l, slot);
    l->now++;
}
