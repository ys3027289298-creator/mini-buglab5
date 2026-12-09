#include <stddef.h>
/* 租约：过期时间与续约。 */
typedef struct { long expire_at; long ttl; int holder; } lease_t;
void lease_init(lease_t *l, long ttl, int holder);
int  lease_renew(lease_t *l, long now);
int  lease_held(const lease_t *l, long now);
