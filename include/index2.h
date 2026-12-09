#include <stddef.h>
/* 键到下标的映射：键是定长八字节。 */
#define IX 16
typedef struct { unsigned char key[8]; int idx; int used; } ixent_t;
typedef struct { ixent_t e[IX]; int n; } ixt_t;
void ix_init(ixt_t *t);
int  ix_put(ixt_t *t, const unsigned char *key, int idx);
int  ix_get(const ixt_t *t, const unsigned char *key);
