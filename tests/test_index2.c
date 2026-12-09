#include <stdio.h>
#include "index2.h"
int main(void) {
    static ixt_t t;
    ix_init(&t);
    unsigned char k1[8] = {1, 2, 0, 9, 9, 9, 9, 9};
    unsigned char k2[8] = {1, 2, 0, 7, 7, 7, 7, 7};
    ix_put(&t, k1, 11);
    ix_put(&t, k2, 22);
    printf("index2: k1=%d k2=%d (should be 11 and 22)\n", ix_get(&t, k1), ix_get(&t, k2));
    return 0;
}
