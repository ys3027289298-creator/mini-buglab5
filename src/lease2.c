#include "lease2.h"
#include <limits.h>

/*
 * 旧实现把 expire_at 写成 now（漏了 + ttl）：每续一次，到期时刻就退回到
 * 调用瞬间，续完立刻过期，而且续得越勤过期越早——这就是“续过之后比不续
 * 还短”的来源。接口每次都返回“成功”，因为 renew 里没有任何失败路径。
 *
 * 正确语义：续约 = 把窗口重置为 [now, now + ttl)。expire_at 必须是
 * now + ttl；同时必须防止 now + ttl 越过 LONG_MAX 后回绕成过去的时刻。
 */
void lease_init(lease_t *l, long ttl, int holder) {
    if (!l) return;
    l->ttl = ttl > 0 ? ttl : 0;
    l->holder = holder;
    /* 起点固定为 0 时刻，初始窗口就是 [0, ttl)。 */
    l->expire_at = l->ttl;
}

/* now + ttl 的饱和加法：宁可停在 LONG_MAX，也不回绕到过去。 */
static long sat_add(long now, long ttl) {
    if (ttl > 0 && now > LONG_MAX - ttl)
        return LONG_MAX;
    return now + ttl;
}

int lease_acquire(lease_t *l, long ttl, int holder, long now) {
    if (!l || ttl <= 0)
        return 0;
    l->ttl = ttl;
    l->holder = holder;
    /* 窗口 [now, now + ttl)：与 renew 使用同一套饱和加法。 */
    l->expire_at = sat_add(now, ttl);
    return 1;
}

int lease_renew(lease_t *l, long now) {
    if (!l || l->ttl <= 0)
        return 0;
    /*
     * 续约就是无条件地把窗口重置为 [now, now + ttl)，不依赖旧窗口是否还有
     * 效。唯一的失败是参数非法（l 为空 / ttl <= 0）；因此“返回 1”与
     * “续约后 lease_held(l, now) 为真”在所有 now 上恒等价。落库时写回
     * expire_at 这个绝对时刻，重启或换进程按同一时基读出来仍然有效。
     */
    l->expire_at = sat_add(now, l->ttl);
    return 1;
}

int lease_expired(const lease_t *l, long now) {
    if (!l || l->ttl <= 0) return 1;
    /* 半开区间：到达 expire_at 的那一时刻即失效。 */
    return now >= l->expire_at;
}

int lease_held(const lease_t *l, long now) { return !lease_expired(l, now); }

long lease_remaining(const lease_t *l, long now) {
    if (lease_expired(l, now)) return 0;
    return l->expire_at - now;
}
