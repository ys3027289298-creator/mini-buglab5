#include "ringlog.h"
void rlog_init(rlog_t *l) { l->w = l->r = l->lost = 0; }
void rlog_write(rlog_t *l, int x) {
    l->v[l->w % RL] = x;
    l->w++;
    /* 可读窗口只有最近 RL 条：一旦未读数超过容量，立刻把读指针
       推到最旧的可读位置 w-RL。被跳过的槽位内容已被本次写入覆盖，
       读端不能再碰；此后恒有 w-r <= RL，条数与顺序都受容量约束 */
    if (l->w - l->r > RL) {
        l->r = l->w - RL;
        l->lost++;
    }
}
int rlog_read(rlog_t *l, int *out) {
    if (l->r == l->w) return 0;
    *out = l->v[l->r % RL];
    l->r++;
    return 1;
}
unsigned rlog_lost(const rlog_t *l) { return l->lost; }
