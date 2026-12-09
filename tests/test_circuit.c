#include <stdio.h>
#include "circuit.h"
int main(void) {
    setbuf(stdout, NULL);
    cb_t c;
    cb_init(&c, 2);
    cb_result(&c, 0); cb_result(&c, 0);
    printf("circuit: after 2 fails open=%d allow=%d (expect open 1)\n", c.open, cb_allow(&c));
    cb_result(&c, 1); cb_result(&c, 1); cb_result(&c, 1);
    printf("circuit: after 3 ok open=%d allow=%d (expect open 0)\n", c.open, cb_allow(&c));
    return 0;
}
