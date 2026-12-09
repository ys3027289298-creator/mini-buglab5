#include "memalign.h"
#include <stdint.h>

/*
 * 从 base 起、容量 cap 的缓冲里，按 align 对齐切出 size 字节。
 * *off 是下一个空闲字节在缓冲内的偏移（游标，会被推进）。
 * 成功返回块指针，失败（参数非法或剩余容量不足）返回 NULL 且 *off 不变。
 *
 * 关键点：补齐量必须是“最小非负”的——当 *off 已经对齐时 pad 为 0。
 * 旧实现用 align - (*off % align)，余数为 0 时会补一整个 align，
 * 而 size 又是 align 的整数倍时，每次切完游标仍对齐，于是每两块之间
 * 都凭空多出 align 字节，128 条报文会累计多占上千字节并提前耗尽缓冲。
 */
void *align_alloc(void *base, size_t cap, size_t *off, size_t size, size_t align) {
    if (base == NULL || off == NULL || align == 0)
        return NULL;

    size_t cur = *off;
    size_t pad;
    if ((align & (align - 1)) == 0) {
        /* 对齐值按 C 约定必为 2 的幂（8/16/64 都走这里）：
         * pad = (-cur) & (align - 1)，已对齐时为 0，且无除法开销。 */
        size_t mask = align - 1;
        pad = (size_t)(0 - cur) & mask;
    } else {
        size_t rem = cur % align;
        pad = (align - rem) % align;
    }

    /* cur + pad 与 start + size 都要防回绕，再做容量判定 */
    if (pad > SIZE_MAX - cur)
        return NULL;
    size_t start = cur + pad;
    if (start > cap || size > cap - start)
        return NULL;

    *off = start + size;
    return (unsigned char *)base + start;
}
