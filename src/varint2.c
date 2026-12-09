#include "varint2.h"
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
    uint64_t v = 0;
    int shift = 0;
    /* 没有判 shift 上限，坏数据会一直移下去 */
    for (size_t i = 0; i < n; i++) {
        v |= (uint64_t)(in[i] & 0x7F) << shift;
        shift += 7;
        if (!(in[i] & 0x80)) { *out = v; return i + 1; }
    }
    return 0;
}
