#ifndef BTREE2_H
#define BTREE2_H

#include <stddef.h>

/*
 * 有序节点（B 树叶子节点形态）：容量运行时可配的升序键数组。
 *
 * 不变量（任何时刻都成立）：
 *   1. 0 <= n <= cap；bnode_count() 报的数就是实际键数；
 *   2. key[0..n) 严格升序、互不相同；
 *   3. 节点满了且来了一个新键时，bnode_insert() 返回 0 表示失败，
 *      已有键一个都不挪掉、状态不变——绝不挤掉旧键；
 *   4. 插入已存在的键是幂等 no-op，返回 1 且 n 不变，
 *      因此同一个键在节点里只出现一次（上层去重以此为准）。
 *
 * 键是 int；容量由 bnode_init 的 cap 决定，题目要求覆盖 4..1024
 * 每一档，并能配到 1000000 做规模验证。缓冲由 malloc 分配，
 * 用 bnode_free() 释放；bnode_clear() 只清零计数、保留缓冲，
 * 供压测轮次复用。
 */

/* 题述事故节点的容量：四。保留这个阶常量以延续原组件约定。 */
#define BK 4

typedef struct bnode {
    int *key;   /* 升序键数组，长度 cap，前 n 项有效 */
    int cap;    /* 容量，init 后 >= 1 */
    int n;      /* 当前键数，0 <= n <= cap */
    /* 以下为旧固定阶节点结构的兼容字段，实现不使用；保留只为让按旧
     * 结构体书写的调用代码仍能编译（如 n.leaf = 1）。 */
    int leaf;
    int child[BK + 1];
} bnode_t;

/* 初始化容量为 cap 的节点；cap <= 0 或内存不足返回 -1，成功返回 0。 */
int  bnode_init(bnode_t *n, int cap);

/* 释放节点持有的缓冲并把字段复位；可对零值节点安全调用。 */
void bnode_free(bnode_t *n);

/* 清空节点（n 置 0），保留容量与缓冲。 */
void bnode_clear(bnode_t *n);

/* 实际键数；未初始化节点返回 0。 */
int  bnode_count(const bnode_t *n);

/* 容量。 */
int  bnode_cap(const bnode_t *n);

/* 在有序键里二分查找：命中返回下标（>= 0），未命中返回 -1。 */
int  bnode_find(const bnode_t *n, int key);

/* 键是否在节点中：在返回 1，否则 0。 */
int  bnode_contains(const bnode_t *n, int key);

/*
 * 插入一个键：
 *   - 键已存在：幂等成功，返回 1，节点内容与计数不变；
 *   - 键是新键且节点未满：按升序插入，n 加一，返回 1；
 *   - 键是新键且节点已满：拒绝，返回 0，节点内容与计数完全不变。
 * 不再有“满了就挤掉第一个”的行为。
 */
int  bnode_insert(bnode_t *n, int key);

#endif /* BTREE2_H */
