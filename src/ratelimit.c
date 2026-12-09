#include "ratelimit.h"
void rl2_init(rl2_t *r, long cap, long rate_ms) {
    r->cap = cap; r->rate_ms = rate_ms; r->tokens = cap; r->last = 0;
}
int rl2_take(rl2_t *r, long now) {
    /* 补令牌用 now - last 除以 rate，但 last 没更新，同一个 now 反复补 */
    long add = (now - r->last) / r->rate_ms;
    r->tokens += add;
    if (r->tokens > r->cap) r->tokens = r->cap;
    if (r->tokens <= 0) return 0;
    r->tokens--;
    return 1;
}
