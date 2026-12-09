#include "lease2.h"
void lease_init(lease_t *l, long ttl, int holder) { l->ttl = ttl; l->holder = holder; l->expire_at = ttl; }
int lease_renew(lease_t *l, long now) {
    /* 用 now 而不是 now + ttl，续约之后立刻过期 */
    l->expire_at = now;
    return 1;
}
int lease_held(const lease_t *l, long now) { return now < l->expire_at; }
