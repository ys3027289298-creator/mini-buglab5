#include <stddef.h>
/* 简单 B 树节点：固定阶，key 升序。 */
#define BK 4
typedef struct { int key[BK]; int n; int leaf; int child[BK+1]; } bnode_t;
/* 在一个节点里找位置 */
int bnode_find(const bnode_t *n, int key);
/* 插入到一个叶子节点，满了返回 0 */
int bnode_insert(bnode_t *n, int key);
