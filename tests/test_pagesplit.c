#include <stdio.h>
#include "pagesplit.h"
int main(void) {
    unsigned char page[16];
    page[0] = 4; page[1] = 0;              /* 一条 4 字节 */
    for (int i = 2; i < 6; i++) page[i] = (unsigned char)i;
    page[6] = 200; page[7] = 0;            /* 声明 200 字节，页只有 16 */
    printf("pagesplit: count=%d (expect 2 but second overflows)\n", ps_count(page, 16));
    size_t a = 0, b = 0;
    printf("pagesplit: span1=%d from=%zu to=%zu\n", ps_span(page, 16, 1, &a, &b), a, b);
    return 0;
}
