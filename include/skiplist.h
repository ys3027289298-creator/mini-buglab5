#include <stddef.h>
/* 跳表：固定层数，查找与插入。 */
#define SL 16
#define SLLV 4
typedef struct { int key; int next[3]; } snode_t;
typedef struct { snode_t n[SL]; int head[3]; int used; } slist_t;
void slist_init(slist_t *s);
int  slist_put(slist_t *s, int key);
int  slist_has(const slist_t *s, int key);
