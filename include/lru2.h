#include <stddef.h>
/* LRU：容量固定，命中统计。 */
#define LR 8
typedef struct { int key[LR]; int val[LR]; unsigned tick[LR]; int n; unsigned now; } lru2_t;
void lru2_init(lru2_t *l);
int  lru2_get(lru2_t *l, int key, int *out);
void lru2_put(lru2_t *l, int key, int val);
