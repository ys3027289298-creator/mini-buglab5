#include <stdio.h>
#include "varint2.h"
int main(void) {
    unsigned char buf[16];
    size_t n = vi_write(300, buf, sizeof buf);
    uint64_t v = 0;
    size_t r = vi_read(buf, n, &v);
    printf("varint2: write=%zu read=%zu value=%llu\n", n, r, (unsigned long long)v);
    /* 全 0x80 的坏数据 */
    unsigned char bad[12];
    for (int i = 0; i < 12; i++) bad[i] = 0x80;
    uint64_t x = 0;
    printf("varint2: bad read=%zu\n", vi_read(bad, 12, &x));
    return 0;
}
