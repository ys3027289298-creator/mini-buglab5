#include <stdio.h>
#include "lease2.h"
int main(void) {
    setbuf(stdout, NULL);
    lease_t l;
    lease_init(&l, 100, 1);
    printf("lease2: at t=50 held=%d (expect 1)\n", lease_held(&l, 50));
    lease_renew(&l, 50);
    printf("lease2: after renew at 50, held=%d (expect 1)\n", lease_held(&l, 50));
    printf("lease2: at t=120 held=%d (expect 1)\n", lease_held(&l, 120));
    return 0;
}
