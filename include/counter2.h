#include <stddef.h>
/* 分桶计数：按键哈希到桶，桶内累加。CB 为桶数上限，实际桶数可在初始化时配置。 */
#define CB 512
typedef struct { long v[CB]; int nb; } cnt2_t;
/* 按默认桶数（CB）初始化 */
void cnt2_init(cnt2_t *c);
/* 按指定桶数初始化，nb 落在 [1, CB] 之外时回退到 CB */
void cnt2_init_n(cnt2_t *c, int nb);
void cnt2_add(cnt2_t *c, unsigned key, long d);
long cnt2_total(const cnt2_t *c);
/* 当前实际桶数 */
int  cnt2_nb(const cnt2_t *c);
