#include <stdio.h>
#include "backoff.h"
int main(void) {
    setbuf(stdout, NULL);
    bo_t b;
    bo_init(&b, 10, 1000);
    long last = 0;
    for (int i = 0; i < 12; i++) { last = bo_next(&b); printf("  %ld", last); }
    printf("\nbackoff: cap=1000 last=%ld\n", last);
    /* 极大 base */
    bo_init(&b, 1L << 60, 1L << 61);
    printf("backoff: huge base next=%ld\n", bo_next(&b));
    printf("backoff: huge base next2=%ld\n", bo_next(&b));
    return 0;
}
