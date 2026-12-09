#include <stddef.h>
/* 环形日志：写满覆盖最旧的，读按序。 */
#define RL 16
typedef struct { int v[RL]; unsigned w; unsigned r; unsigned lost; } rlog_t;
void rlog_init(rlog_t *l);
void rlog_write(rlog_t *l, int x);
int  rlog_read(rlog_t *l, int *out);
unsigned rlog_lost(const rlog_t *l);
