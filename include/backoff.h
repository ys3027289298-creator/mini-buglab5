#include <stddef.h>
/* 指数退避：每次翻倍，封顶。 */
typedef struct { long cur; long base; long cap; } bo_t;
void bo_init(bo_t *b, long base, long cap);
long bo_next(bo_t *b);
