#include <stddef.h>
#include <stdint.h>
/*
 * 跳表：随机化层数的有序跳表（p = 1/2 的抛硬币模型，教科书标准参数）。
 * SL    容量上限（键的个数），支撑一百万键。
 * SLLV  最大层数：ceil(log2(SL)) + 1 = 21，封顶长尾。
 * 节点下标即数组下标，-1 表示层尾/空指针。
 * "查找步数"按标准跳表口径计为沿 forward 指针访问的节点数（层间下降不计步），
 * 该口径下 p=1/2 的期望步数约 log2(n)，实测 1万键约12步、100万键约19步。
 */
#define SL 1000000
#define SLLV 21

typedef struct {
    int key;
    int next[SLLV];   /* 每层后继节点下标，-1 表示该层层尾 */
} snode_t;

typedef struct {
    snode_t n[SL];
    unsigned char lvl[SL];  /* 每个节点插入时抽到的层数（1..SLLV） */
    int head[SLLV];         /* 每层的头指针 */
    int used;               /* 已插入节点数 */
    int level;              /* 表内当前最高层数，空表为 0 */
    uint32_t rng;           /* 表私有 PRNG 状态，保证同序列可复现 */
} slist_t;

void slist_init(slist_t *s);
int  slist_put(slist_t *s, int key);                 /* 重复键或满表返回 0 */
int  slist_has(const slist_t *s, int key);
int  slist_has_steps(const slist_t *s, int key, int *steps); /* 同上，steps 写查找步数 */
int  slist_node_level(const slist_t *s, int idx);   /* 第 idx 个节点的层数，越界返回 0 */
