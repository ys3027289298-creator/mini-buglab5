#include <stdio.h>
#include <stdint.h>
#include "memalign.h"
int main(void) {
    static unsigned char buf[256];
    size_t off = 0;
    void *a = align_alloc(buf, sizeof buf, &off, 8, 8);
    printf("memalign: first ptr%%8=%d (expect 0)\n", (int)((uintptr_t)a % 8));
    void *b = align_alloc(buf, sizeof buf, &off, 8, 8);
    printf("memalign: second ptr%%8=%d\n", (int)((uintptr_t)b % 8));
    void *c = align_alloc(buf, sizeof buf, &off, 8, 16);
    printf("memalign: third ptr%%16=%d\n", (int)((uintptr_t)c % 16));
    return 0;
}
