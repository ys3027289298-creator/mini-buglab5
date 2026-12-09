#include "memalign.h"
void *align_alloc(void *base, size_t cap, size_t *off, size_t size, size_t align) {
    /* 补齐用 (align - off % align)，off 对齐时补成 align 而不是 0 */
    size_t pad = align - (*off % align);
    size_t start = *off + pad;
    if (start + size > cap) return 0;
    *off = start + size;
    return (unsigned char *)base + start;
}
