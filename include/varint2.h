#include <stddef.h>
#include <stdint.h>
/* 变长整数编码，返回写入字节数；缓冲不够返回 0。 */
size_t vi_write(uint64_t v, unsigned char *out, size_t cap);
/*
 * 解码，返回读掉的字节数；坏输入返回 0 且不改写 *out。
 * 坏输入包括：段内无终止字节（截断）、超过 10 字节仍有续位、
 * 第 10 字节携带超过 64 位的值。成功时返回的字节数 <= n。
 */
size_t vi_read(const unsigned char *in, size_t n, uint64_t *out);
