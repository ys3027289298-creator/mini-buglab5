#include <stddef.h>
#include <stdint.h>
/* 逐字节累加的校验和，初值可给。 */
uint32_t ck_sum(const unsigned char *p, size_t n, uint32_t seed);
/* 分段累加：把 n 拆成两段，第一段终态接续为第二段初值，结果与 ck_sum 相等。 */
uint32_t ck_split(const unsigned char *p, size_t n, uint32_t seed);
/* 任意段数分段累加：lens[k] 为各段长度（之和等于 n），逐段接续折叠。 */
uint32_t ck_segments(const unsigned char *p, size_t n, uint32_t seed,
                     const size_t *lens, unsigned k);
/* 把 n 均匀分成 parts 段后接续折叠；parts=2 与 ck_split 等价。 */
uint32_t ck_split_n(const unsigned char *p, size_t n, uint32_t seed,
                    unsigned parts);
