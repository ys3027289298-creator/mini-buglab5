#include <stdio.h>
#include "poolfree.h"
int main(void) {
    pfree_t p;
    pfree_init(&p);
    int a = pfree_take(&p);
    pfree_give(&p, a);
    pfree_give(&p, a);   /* 重复归还 */
    printf("poolfree: count=%d (expect 0)\n", pfree_count(&p));
    int b = pfree_take(&p);
    int c = pfree_take(&p);
    printf("poolfree: b=%d c=%d count=%d\n", b, c, pfree_count(&p));
    return 0;
}
