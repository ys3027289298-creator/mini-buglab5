#ifndef RL2_RATELIMIT_H
#define RL2_RATELIMIT_H

#include <stddef.h>

/*
 * 令牌桶限流（lazy refill，时间由调用方注入）。
 *
 * 字段沿用历史接口，保持 ABI/源码兼容：
 *   tokens   当前令牌数（整数，始终落在 [0, cap]）
 *   cap      桶容量，即同一时刻允许的突发上限；初始化时为满桶
 *   rate_ms  每发放一个令牌所需的时间量子，与 now 同单位（接口命名沿用 ms）
 *   last     上一次已记账的时间戳
 *
 * 线性补充规则（修正旧实现 last 从不更新的缺陷）：
 *   add  = (now - last) / rate_ms          （整令牌数，向下取整）
 *   tokens = min(cap, tokens + add)
 *   last += add * rate_ms                  （时间戳随补充推进，保留不足
 *                                           一个量子的余量，长期严格线性）
 */
typedef struct {
    long tokens;
    long cap;
    long rate_ms;
    long last;
} rl2_t;

/* 初始化：满桶，时间戳归零；rate_ms <= 0 时按 1 个时间单位/令牌处理。 */
void rl2_init(rl2_t *r, long cap, long rate_ms);

/* 按当前时间 now 线性补充令牌，并更新时间戳。返回本次实际入账的令牌数
 * （受 cap 截断；时间未前进或不足一个量子时返回 0）。 */
long rl2_refill(rl2_t *r, long now);

/* 扣减一个令牌：有令牌则扣减并返回 1（放行），否则返回 0（拒绝）。 */
int  rl2_consume(rl2_t *r);

/* 服务端入口路径的一次请求：先补充、再扣减，返回 1 放行 / 0 限流。 */
int  rl2_take(rl2_t *r, long now);

/* 读取当前令牌快照（不触发补充）。 */
long rl2_remaining(const rl2_t *r);

#endif /* RL2_RATELIMIT_H */
