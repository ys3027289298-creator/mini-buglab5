#include <stddef.h>

/*
 * 租约：一条记录“某持有者在一段时间内独占某资源”的凭证。
 * 服务端选主、租约表持久化、前端展示“谁持有 / 还剩多久”都依赖这里的语义：
 *
 *   expire_at 是绝对到期时刻（与 now 同一时基），单位与 ttl / now 一致；
 *   init 隐含的起点是 0 时刻，因此初始 expire_at = ttl。
 *   ttl 是租约期限，只有 ttl > 0 的租约才可能被持有。
 *
 * 关键不变量：
 *   - 续约成功后 expire_at == now + ttl，且此刻 lease_held 为真；
 *   - 不续约时，时刻走到 expire_at 的那一下租约即失效（半开区间）；
 *   - lease_renew 的返回值与续约后 lease_held(l, now) 永远一致。
 *
 * expire_at 用 long 存绝对时刻；now + ttl 超出 LONG_MAX 时收敛到
 * LONG_MAX，而不是回绕成过去的时刻（回绕正是“越续越短”的另一条路径）。
 */
typedef struct {
    long expire_at; /* 绝对到期时刻（与 now 同时基） */
    long ttl;       /* 期限 */
    int  holder;    /* 当前持有者标识，0 表示无人持有 */
} lease_t;

/* 初始化：holder 从 0 时刻起获得 ttl 期限的租约（等价于 acquire(..., 0)）。 */
void lease_init(lease_t *l, long ttl, int holder);

/*
 * 在 now 时刻获取租约：窗口为 [now, now + ttl)，成功返回 1。
 * 选主路径与租约表落库应使用这个入口——线上 now 是真实时基（如 epoch），
 * 不是 0，因此不能依赖 init 的隐含起点。
 */
int lease_acquire(lease_t *l, long ttl, int holder, long now);

/*
 * 续约：把到期时刻推进到 now + ttl，成功返回 1。
 * ttl <= 0（非法期限）或 l 为空时返回 0，且不改变 expire_at；
 * 其余情况下返回 1，并在同一 now 上 lease_held 必为真。
 */
int lease_renew(lease_t *l, long now);

/* 当前是否仍持有：now 严格小于 expire_at，且 ttl > 0。 */
int lease_held(const lease_t *l, long now);

/* 已失效即 now >= expire_at（与 !lease_held 的过期部分一致）。 */
int lease_expired(const lease_t *l, long now);

/* 剩余期限；已失效返回 0。供接口层展示“还有多久到期”。 */
long lease_remaining(const lease_t *l, long now);
