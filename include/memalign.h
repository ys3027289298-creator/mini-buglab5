#include <stddef.h>
/*
 * 按对齐要求从缓冲里切一块。
 * base/cap：缓冲首址与总容量；off：字节游标（入参为下一个空闲偏移，出参推进到块尾）。
 * size：申请字节数；align：对齐要求（须 > 0，8/16/64 等 2 的幂走无除法快路径）。
 * 返回 base 内最小的、相对 base 按 align 对齐的起点；*off 已对齐时不再补字节。
 * 成功返回块指针并推进 *off；参数非法或剩余容量不足返回 NULL，*off 保持不变。
 * 注意：base 自身需满足 align 对齐（或由调用方在带余量的对齐 arena 上使用）。
 */
void *align_alloc(void *base, size_t cap, size_t *off, size_t size, size_t align);
