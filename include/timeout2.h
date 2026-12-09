#include <stddef.h>
/* 超时上下文：给定预算，逐次扣减。 */
typedef struct { long budget; long spent; } to_t;
void to_init(to_t *t, long budget);
int  to_charge(to_t *t, long cost);
long to_left(const to_t *t);
