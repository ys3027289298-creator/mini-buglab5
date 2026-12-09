#include <stdio.h>
#include "deque2.h"
int main(void) {
    dq_t q;
    dq_init(&q);
    int v;
    dq_push_back(&q, 1);
    dq_push_back(&q, 2);
    dq_push_front(&q, 0);
    printf("deque2: pop_front=%d", dq_pop_front(&q, &v)); printf(" v=%d\n", v);
    printf("deque2: pop_front=%d", dq_pop_front(&q, &v)); printf(" v=%d (expect 1)\n", v);
    return 0;
}
