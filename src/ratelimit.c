#include "ratelimit.h"

/*
 * 令牌桶限流的正确实现。
 *
 * 旧实现的缺陷（见 tests/test_ratelimit.c 的基线演示）：
 *   long add = (now - r->last) / r->rate_ms;  // r->last 永远是 0
 *   r->tokens += add;                         // 同一个 now 每次都重复补
 * ...且补充后从不更新 r->last，导致同一时刻的 200 个请求全部被放行
 * （基线输出 ok=200，正确值应为 cap=4）。
 *
 * 这里在每次补充后按“本次发放的整量子数”推进时间戳：
 *   r->last += add * r->rate_ms;
 * 而不是 r->last = now —— 后者会把 (now-last) % rate_ms 的零头每次
 * 丢弃；当调用间隔小于一个量子（高密度入口路径的常态）时，相邻两次
 * 记账区间永远凑不够一个量子，令牌将再也补不上，破坏“按时间线性补充”
 * 与“千万次后通过量与时间成正比”两条验收线。
 */

void rl2_init(rl2_t *r, long cap, long rate_ms) {
    if (r == NULL) return;
    if (cap < 0) cap = 0;
    r->cap = cap;
    r->rate_ms = rate_ms > 0 ? rate_ms : 1;
    r->tokens = cap;   /* 初始满桶：同一时刻的突发最多通过 cap 个 */
    r->last = 0;
}

long rl2_refill(rl2_t *r, long now) {
    if (r == NULL) return 0;

    long elapsed = now - r->last;
    if (elapsed <= 0) return 0;          /* 同一时刻连打 / 时钟未前进 */

    long add = elapsed / r->rate_ms;     /* 线性补充：整令牌 */
    if (add <= 0) return 0;              /* 不足一个量子，零头留待下次 */

    long next = r->tokens + add;
    if (next > r->cap) next = r->cap;    /* 桶满：超出容量的补充丢弃 */
    r->tokens = next;

    /* 验收线 3：补充之后时间戳必须更新（只推进已入账的量子，保留余量）。 */
    r->last += add * r->rate_ms;
    return add;
}

int rl2_consume(rl2_t *r) {
    if (r == NULL || r->tokens <= 0) return 0;
    r->tokens -= 1;
    return 1;
}

int rl2_take(rl2_t *r, long now) {
    rl2_refill(r, now);
    return rl2_consume(r);
}

long rl2_remaining(const rl2_t *r) {
    return r == NULL ? 0 : r->tokens;
}
