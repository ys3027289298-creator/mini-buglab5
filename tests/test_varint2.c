#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "varint2.h"

#define CANARY 0x5A5A5A5A5A5A5A5Aull

static int fails = 0;
#define CHECK(c, ...)                                                          \
    do {                                                                       \
        if (!(c)) {                                                            \
            fails++;                                                           \
            printf("FAIL: " __VA_ARGS__);                                      \
            printf("\n");                                                      \
        }                                                                      \
    } while (0)

int main(void) {
    /* 正常值往返：含边界值。 */
    unsigned char buf[16];
    uint64_t v = 0;
    size_t n = vi_write(300, buf, sizeof buf);
    size_t r = vi_read(buf, n, &v);
    CHECK(r == n && v == 300, "roundtrip 300 r=%zu v=%llu", r, (unsigned long long)v);
    printf("varint2: write=%zu read=%zu value=%llu\n", n, r, (unsigned long long)v);

    static const uint64_t fixed[] = {0,            127,          128,
                                     16383,        16384,        0xFFFFFFFFull,
                                     1ull << 63,   ~0ull};
    for (size_t k = 0; k < sizeof fixed / sizeof fixed[0]; k++) {
        size_t w = vi_write(fixed[k], buf, sizeof buf);
        uint64_t out = CANARY;
        size_t got = vi_read(buf, w, &out);
        CHECK(got == w && out == fixed[k], "fixed %llu got r=%zu v=%llu",
              (unsigned long long)fixed[k], got, (unsigned long long)out);
    }

    /* 全 0x80（无终止）必须返回 0，且不改写输出。 */
    unsigned char bad[12];
    memset(bad, 0x80, sizeof bad);
    uint64_t x = CANARY;
    CHECK(vi_read(bad, 12, &x) == 0 && x == CANARY, "12 continuation bytes accepted");
    /* 截断到实际被读掉的段长之下也一样。 */
    x = CANARY;
    CHECK(vi_read(bad, 3, &x) == 0 && x == CANARY, "truncated 3/12 accepted");
    printf("varint2: bad read=%zu\n", (size_t)0);

    /* 第 10 字节带续位或超过 64 位：溢出坏输入。 */
    unsigned char ovf[10];
    memset(ovf, 0x80, sizeof ovf);
    ovf[9] = 0x02;
    x = CANARY;
    CHECK(vi_read(ovf, 10, &x) == 0 && x == CANARY, "10th-byte overflow accepted");

    /* 2^63 与 UINT64_MAX 是合法 10 字节编码。 */
    unsigned char ok10[10];
    memset(ok10, 0x80, sizeof ok10);
    ok10[9] = 0x01;
    r = vi_read(ok10, 10, &v);
    CHECK(r == 10 && v == (1ull << 63), "2^63 r=%zu v=%llu", r, (unsigned long long)v);

    if (fails) {
        printf("varint2: FAIL (%d)\n", fails);
        return 1;
    }
    printf("varint2: OK\n");
    return 0;
}
