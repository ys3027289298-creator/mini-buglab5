#include <stdio.h>
#include "counter2.h"
int main(void) {
    setbuf(stdout, NULL);
    static cnt2_t c;
    cnt2_init(&c);
    for (unsigned i = 0; i < 8; i++) cnt2_add(&c, i, 1);
    int used = 0;
    for (int i = 0; i < CB; i++) if (c.v[i]) used++;
    printf("counter2: total=%ld buckets_used=%d (8 keys, 8 buckets)\n", cnt2_total(&c), used);
    return 0;
}
