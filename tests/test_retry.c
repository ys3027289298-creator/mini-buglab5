#include <stdio.h>
#include "retry.h"
static int always_fail(int a, void *c) { (void)a; (void)c; return 0; }
static int count = 0;
static int fail_n(int a, void *c) { (void)a; (void)c; count++; return 0; }
int main(void) {
    setbuf(stdout, NULL);
    printf("retry: always fail max 3 -> %d count=%d\n", retry_do(always_fail, 0, 3), 0);
    count = 0;
    retry_do(fail_n, 0, 3);
    printf("retry: attempts made=%d (expect 3)\n", count);
    return 0;
}
