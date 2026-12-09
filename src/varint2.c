#include "varint2.h"

/* 一个 uint64 的变长编码最多 10 字节：前 9 字节各带 7 位，第 10 字节只剩 1 位。 */
#define VI_MAX_BYTES 10

size_t vi_write(uint64_t v, unsigned char *out, size_t cap) {
    size_t o = 0;
    do {
        if (o >= cap) return 0;
        unsigned char b = (unsigned char)(v & 0x7F);
        v >>= 7;
        if (v) b |= 0x80;
        out[o++] = b;
    } while (v);
    return o;
}

size_t vi_read(const unsigned char *in, size_t n, uint64_t *out) {
    /* 空段、空指针一律按坏输入处理，且不改写 *out。 */
    if (n == 0 || in == NULL || out == NULL) return 0;

    uint64_t v = 0;
    size_t lim = n < VI_MAX_BYTES ? n : VI_MAX_BYTES;

    for (size_t i = 0; i < lim; i++) {
        uint64_t b = in[i];

        if (i == VI_MAX_BYTES - 1) {
            /* 第 10 字节只有最低位有效；续位或其他位都表示超过 64 位，溢出。 */
            if (b > 1) return 0;
            v |= b << 63;
            *out = v;
            return i + 1;
        }

        v |= (b & 0x7F) << (7 * i);
        if (!(b & 0x80)) {
            *out = v;
            return i + 1;
        }
    }

    /* 前 lim 个字节全是续位：数据截断，或超过 10 字节仍无终止。 */
    return 0;
}
