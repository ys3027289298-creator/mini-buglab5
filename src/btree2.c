#include "btree2.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* 二分下界：返回第一个 key[lo] >= key 的位置（范围 [0, n]）。 */
static int bnode_lower_bound(const bnode_t *n, int key) {
    int lo = 0;
    int hi = n->n;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (n->key[mid] < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

int bnode_init(bnode_t *n, int cap) {
    if (n == NULL)
        return -1;
    n->key = NULL;
    n->cap = 0;
    n->n = 0;
    if (cap <= 0)
        return -1;
    /* 防 int 容量乘 sizeof(int) 溢出；题目最大到 1e6，这里只是兜底。 */
    if ((size_t)cap > (size_t)INT_MAX / sizeof(int))
        return -1;
    int *buf = (int *)malloc((size_t)cap * sizeof(int));
    if (buf == NULL)
        return -1;
    n->key = buf;
    n->cap = cap;
    n->n = 0;
    return 0;
}

void bnode_free(bnode_t *n) {
    if (n == NULL)
        return;
    free(n->key);
    n->key = NULL;
    n->cap = 0;
    n->n = 0;
}

void bnode_clear(bnode_t *n) {
    if (n == NULL)
        return;
    n->n = 0;
}

int bnode_count(const bnode_t *n) {
    if (n == NULL || n->key == NULL)
        return 0;
    return n->n;
}

int bnode_cap(const bnode_t *n) {
    if (n == NULL)
        return 0;
    return n->cap;
}

int bnode_find(const bnode_t *n, int key) {
    if (n == NULL || n->key == NULL || n->n <= 0)
        return -1;
    int i = bnode_lower_bound(n, key);
    if (i < n->n && n->key[i] == key)
        return i;
    return -1;
}

int bnode_contains(const bnode_t *n, int key) {
    return bnode_find(n, key) >= 0 ? 1 : 0;
}

int bnode_insert(bnode_t *n, int key) {
    if (n == NULL || n->key == NULL || n->cap <= 0)
        return 0;

    /* 先定位插入点并判重：已存在的键幂等返回，满员时重复键也算成功。 */
    int pos = bnode_lower_bound(n, key);
    if (pos < n->n && n->key[pos] == key)
        return 1;

    /* 新键且容量已满：明确失败，一个槽位都不动——不挤掉任何已有键。 */
    if (n->n >= n->cap)
        return 0;

    /* 把 [pos, n) 右移一格，memmove 处理重叠区间且比逐格搬移快。 */
    memmove(n->key + pos + 1, n->key + pos,
            (size_t)(n->n - pos) * sizeof(int));
    n->key[pos] = key;
    n->n++;
    return 1;
}
