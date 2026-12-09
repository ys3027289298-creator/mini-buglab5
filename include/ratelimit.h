#include <stddef.h>
/* 令牌桶限流：按时间补令牌。 */
typedef struct { long tokens; long cap; long rate_ms; long last; } rl2_t;
void rl2_init(rl2_t *r, long cap, long rate_ms);
int  rl2_take(rl2_t *r, long now);
