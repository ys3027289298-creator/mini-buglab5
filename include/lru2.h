#ifndef LRU2_H
#define LRU2_H

/*
 * lru2 —— 定容 LRU 缓存。
 *
 * 淘汰语义：容量写满后，新键插入淘汰“最久未被访问”的条目，即 LRU
 * 双向链表的尾节点。lru2_get 命中与 lru2_put 更新已存在键都会把对应
 * 节点移到链表头（最近使用），因此淘汰顺序与访问顺序严格一致。
 *
 * 查找用开链哈希（桶数组 + 每槽 h_next 链），命中/插入/淘汰都是 O(1)
 * 期望时间；LRU 顺序用槽位下标上的双向链表维护，没有堆分配，lru2_t
 * 可直接静态或栈分配。
 *
 * 容量两种给法：
 *   lru2_init(&l)      容量取宏 LR，默认 8（与历史版本一致）；
 *                      编译时可用 -DLR=1024 或在 #include 前 #define LR。
 *   lru2_init_cap(&l,c) 运行期指定容量，范围 1..LRU2_MAX_CAP（默认 1024）。
 * 容量在 8..1024 之间任意取值都走同一套代码路径。
 */

#ifndef LR
#define LR 8
#endif

#ifndef LRU2_MAX_CAP
#define LRU2_MAX_CAP 1024
#endif

/* 内联槽位数：同时覆盖编译期 LR 与运行期最大容量。 */
#define LRU2_SLOTS ((LR) > (LRU2_MAX_CAP) ? (LR) : (LRU2_MAX_CAP))

/* 哈希桶数，必须是 2 的幂。默认槽位上限 1024、桶 4096，
 * 满负载时每条哈希链平均长度 <= 0.25。 */
#ifndef LRU2_BUCKET_BITS
#define LRU2_BUCKET_BITS 12
#endif
#define LRU2_BUCKETS (1 << LRU2_BUCKET_BITS)

typedef struct lru2 {
    int key[LRU2_SLOTS];        /* 槽位上的键 */
    int val[LRU2_SLOTS];        /* 槽位上的值 */
    int q_newer[LRU2_SLOTS];    /* LRU 链表：指向更新的邻居（-1 表示无） */
    int q_older[LRU2_SLOTS];    /* LRU 链表：指向更旧的邻居（-1 表示无） */
    int h_next[LRU2_SLOTS];     /* 哈希冲突链上的下一个槽位 */
    int bucket[LRU2_BUCKETS];   /* 哈希桶头槽位，-1 表示空桶 */
    int mru;                    /* 最近使用节点（链表头）槽位 */
    int lru;                    /* 最久未用节点（链表尾）槽位 */
    int cap;                    /* 当前容量 */
    int n;                      /* 已占用槽位数 */
    unsigned now;               /* 访问序号：每次命中/插入递增 */
} lru2_t;

/* 以宏 LR 为容量初始化。重复调用等价于清空后重建。 */
void lru2_init(lru2_t *l);

/* 以运行期容量 cap 初始化；cap 被夹到 [1, LRU2_SLOTS]。 */
void lru2_init_cap(lru2_t *l, int cap);

/* 查键：命中返回 1，把值写入 *out（out 允许为 NULL），并刷新 LRU 位置；
 * 未命中返回 0 且不改变 LRU 顺序。l 为 NULL 时返回 0。 */
int lru2_get(lru2_t *l, int key, int *out);

/* 插入或更新：键已存在则更新值并刷新 LRU；新键在未满时占用新槽，
 * 已满时淘汰最久未用条目后复用其槽位。l 为 NULL 时直接返回。 */
void lru2_put(lru2_t *l, int key, int val);

/* 清空全部条目但保留容量。 */
void lru2_clear(lru2_t *l);

/* 观测接口。 */
int lru2_size(const lru2_t *l);
int lru2_capacity(const lru2_t *l);
/* 最久未用条目的键；仅在非空时调用（可用 lru2_size 判断）。 */
int lru2_lru_key(const lru2_t *l);

#endif /* LRU2_H */
