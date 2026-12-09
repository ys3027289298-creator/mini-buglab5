#include <stddef.h>
#include <stdint.h>
/* 逐字节累加的校验和，初值可给。 */
uint32_t ck_sum(const unsigned char *p, size_t n, uint32_t seed);
/* 分段累加：把 n 拆成两段分别算再合并 */
uint32_t ck_split(const unsigned char *p, size_t n, uint32_t seed);
