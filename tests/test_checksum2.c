#include <stdio.h>
#include "checksum2.h"
int main(void) {
    unsigned char b[16];
    for (int i = 0; i < 16; i++) b[i] = (unsigned char)(i * 7);
    printf("checksum2: whole=0x%08x split=0x%08x (should match)\n",
           ck_sum(b, 16, 0), ck_split(b, 16, 0));
    return 0;
}
