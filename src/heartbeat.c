#include "heartbeat.h"
void hb_init(hb_t *h, long interval) { h->interval = interval; h->last = 0; h->misses = 0; }
void hb_beat(hb_t *h, long now) { h->last = now; h->misses = 0; }
int hb_alive(const hb_t *h, long now) {
    /* 判据少乘了容差，超一个间隔就判失联 */
    return (now - h->last) < h->interval;
}
int hb_misses(const hb_t *h) { return h->misses; }
