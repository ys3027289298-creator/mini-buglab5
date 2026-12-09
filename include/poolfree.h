#include <stddef.h>
/* 块池：位图记占用，分配与释放。 */
#define PB 32
typedef struct { unsigned used[PB]; int n; } pfree_t;
void pfree_init(pfree_t *p);
int  pfree_take(pfree_t *p);
int  pfree_give(pfree_t *p, int i);
int  pfree_count(const pfree_t *p);
