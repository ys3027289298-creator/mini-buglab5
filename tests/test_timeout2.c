#include <stdio.h>
#include "timeout2.h"
int main(void) {
    setbuf(stdout, NULL);
    to_t t;
    to_init(&t, 100);
    printf("timeout2: charge 60 -> %d left=%ld\n", to_charge(&t, 60), to_left(&t));
    printf("timeout2: charge 60 -> %d left=%ld (should fail)\n", to_charge(&t, 60), to_left(&t));
    return 0;
}
