#include <stddef.h>
/* 页内记录切分：每条记录带 16 位小端长度前缀。
 * 记录只在本页内切分：长度前缀超出本页剩余空间的记录视为坏记录，
 * 不跨页续读，也不会让读指针越过页边界。 */

/* 本页内完整记录条数；尾部坏记录不计入。 */
int ps_count(const unsigned char *page, size_t n);
/* 取第 i 条记录的起止。返回 1 成功，0 不存在；
 * 第 i 条之前（含）出现长度前缀超出本页的记录时返回 -1。 */
int ps_span(const unsigned char *page, size_t n, int i, size_t *from, size_t *to);
