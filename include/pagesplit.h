#include <stddef.h>
/* 页内记录切分：每条记录带长度前缀。 */
int ps_count(const unsigned char *page, size_t n);
/* 取第 i 条记录的起止 */
int ps_span(const unsigned char *page, size_t n, int i, size_t *from, size_t *to);
