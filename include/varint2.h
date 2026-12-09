#include <stddef.h>
#include <stdint.h>
/* 变长整数编码，返回写入字节数；缓冲不够返回 0。 */
size_t vi_write(uint64_t v, unsigned char *out, size_t cap);
/* 解码，返回读掉的字节数；数据截断返回 0 */
size_t vi_read(const unsigned char *in, size_t n, uint64_t *out);
