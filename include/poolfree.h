#include <stddef.h>
/* 块池：PB 个定长块，服务端内存中维护占用状态。
 *
 * 用一个 32 位位图记占用：bit i 为 1 表示块 i 已被分配（在用）。
 * pfree_count 始终以位图的置位数为准，因此计数与实际拿出去的块数
 * 严格一致，重复归还不会让计数多减，也不可能为负。
 *
 * 分配/归还均为单字原子读改写：同一位的 0->1 迁移只有一次成功，
 * 多线程下同一块同一时刻只会交给一个调用方。
 */
#define PB 32

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned busy; /* 占用位图，bit i 对应块 i */
    int n;         /* 在用计数镜像，与位图迁移同步；pfree_count 以位图为准 */
} pfree_t;

void pfree_init(pfree_t *p);
int  pfree_take(pfree_t *p);        /* 成功返回块号 0..PB-1；池满返回 -1 */
int  pfree_give(pfree_t *p, int i); /* 合法块号返回 1（重复归还为幂等空操作）；越界返回 0 */
int  pfree_count(const pfree_t *p); /* 当前在用块数，恒为非负 */

#ifdef __cplusplus
}
#endif
