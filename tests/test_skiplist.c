#include <stdio.h>
#include "skiplist.h"
int main(void) {
    static slist_t s;
    slist_init(&s);
    for (int i = 0; i < 16; i++) slist_put(&s, i * 3);
    int miss = 0;
    for (int i = 0; i < 16; i++) if (!slist_has(&s, i * 3)) miss++;
    printf("skiplist: miss=%d (level0 only)\n", miss);
    return 0;
}
