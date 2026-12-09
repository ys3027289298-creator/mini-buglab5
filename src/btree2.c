#include "btree2.h"
int bnode_find(const bnode_t *n, int key) {
    int i = 0;
    while (i < n->n && n->key[i] < key) i++;
    if (i < n->n && n->key[i] == key) return i;
    return -1;
}
int bnode_insert(bnode_t *n, int key) {
    /* 只判 n == BK，满了之后挪位从 n 开始会多挪一格 */
    if (n->n >= BK) return 0;
    int i = n->n;
    while (i > 0 && n->key[i-1] > key) { n->key[i] = n->key[i-1]; i--; }
    n->key[i] = key;
    n->n++;
    return 1;
}
