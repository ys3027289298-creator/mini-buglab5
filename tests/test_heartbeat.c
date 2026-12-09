#include <stdio.h>
#include "heartbeat.h"
int main(void) {
    setbuf(stdout, NULL);
    hb_t h;
    hb_init(&h, 10);
    hb_beat(&h, 0);
    printf("heartbeat: at 5 alive=%d (expect 1)\n", hb_alive(&h, 5));
    printf("heartbeat: at 12 alive=%d (expect 1, one interval)\n", hb_alive(&h, 12));
    printf("heartbeat: at 25 alive=%d (expect 0)\n", hb_alive(&h, 25));
    return 0;
}
