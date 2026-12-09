#include "circuit.h"
void cb_init(cb_t *c, int threshold) { c->threshold = threshold; c->fails = 0; c->open = 0; }
int cb_allow(cb_t *c) { return !c->open; }
void cb_result(cb_t *c, int ok) {
    if (ok) {
        /* 成功只清零，没有把 open 关回去 */
        c->fails = 0;
        return;
    }
    c->fails++;
    if (c->fails >= c->threshold) c->open = 1;
}
