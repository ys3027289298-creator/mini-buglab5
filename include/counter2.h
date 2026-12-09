#include <stddef.h>
/* 分桶计数：按键哈希到桶，桶内累加。 */
#define CB 8
typedef struct { long v[CB]; } cnt2_t;
void cnt2_init(cnt2_t *c);
void cnt2_add(cnt2_t *c, unsigned key, long d);
long cnt2_total(const cnt2_t *c);
