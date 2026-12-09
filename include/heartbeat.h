#include <stddef.h>
/* 心跳：记录最后一次时间，判是否失联。 */
typedef struct { long last; long interval; int misses; } hb_t;
void hb_init(hb_t *h, long interval);
void hb_beat(hb_t *h, long now);
int  hb_alive(const hb_t *h, long now);
int  hb_misses(const hb_t *h);
