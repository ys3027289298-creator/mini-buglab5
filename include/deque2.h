#include <stddef.h>
/* 双端队列：两端进出，容量固定。 */
#define DQ 8
typedef struct { int v[DQ]; int lo; int hi; } dq_t;
void dq_init(dq_t *q);
int  dq_push_front(dq_t *q, int x);
int  dq_push_back(dq_t *q, int x);
int  dq_pop_front(dq_t *q, int *out);
int  dq_pop_back(dq_t *q, int *out);
