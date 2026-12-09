#include <stddef.h>
/* 按对齐要求从缓冲里切一块。 */
void *align_alloc(void *base, size_t cap, size_t *off, size_t size, size_t align);
