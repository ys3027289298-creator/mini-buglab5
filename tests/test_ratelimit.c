#include <stdio.h>
#include "ratelimit.h"
int main(void) {
    setbuf(stdout, NULL);
    rl2_t r;
    rl2_init(&r, 4, 10);
    int ok = 0;
    for (int i = 0; i < 200; i++) ok += rl2_take(&r, 100);
    printf("ratelimit: 200 takes at same instant, ok=%d (should be 4)\n", ok);
    return 0;
}
