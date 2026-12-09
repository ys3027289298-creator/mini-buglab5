#include <stdio.h>
#include "btree2.h"
int main(void) {
    bnode_t n;
    n.n = 0; n.leaf = 1;
    int ok = 0;
    for (int i = 10; i >= 0; i -= 2) ok += bnode_insert(&n, i);
    printf("btree2: inserted=%d n=%d (cap 4)\n", ok, n.n);
    for (int i = 0; i < n.n; i++) printf("  key[%d]=%d\n", i, n.key[i]);
    return 0;
}
