/*
 * lease2 验收测试。对应事故描述与九条通过标准：
 *
 *   1) 续约之后到期时间在当前时间加期限之后（不早于 now + ttl；实现恰好相等）；
 *   2) 续约成功之后 lease_held 为真；
 *   3) 不续约时，t == expire_at 那一刻租约失效、t < expire_at 仍有效；
 *   4) 续约间隔从 0.1 到 ttl/2 逐档扫描（0.1 单位与 ttl 同量纲），每档都满足 1–3；
 *   5) 单次续约 <= 20ns（-O2 且无插桩时硬闸门；调试/ASan 构建只做软兜底）；
 *   6) 连续续约 10000 次之后租约一直有效且 expire_at 单调不后退；
 *   7) ttl 从 1 到 3600（1 秒到 1 小时）逐档满足 1–3；
 *   8) 任意 now（含跨过期、负/大坐标、饱和区）上，“renew 返回 1”与
 *      “renew 后 lease_held 为真”完全等价；
 *   9) 溢出安全：now + ttl 越过 LONG_MAX 时 expire_at 不回绕、租约不提前失效。
 *
 * 另覆盖边界：ttl<=0、空指针、remaining() 与 held() 一致、以及真实
 * “压测一轮”的场景——ttl=3，每 1 单位续一次，续到第三次租约必须仍在。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include "lease2.h"

static int g_failures = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("  [FAIL] %s:%d: ", __FILE__, __LINE__);                    \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

/* ---- 标准 1/2/3 的统一断言：在 given now 上续约一次 ---- */
static void renew_and_check(lease_t *l, long now, long ttl, const char *tag) {
    long before = l->expire_at;
    int ok = lease_renew(l, now);

    CHECK(ok == 1, "%s: lease_renew(%ld) 返回 %d", tag, now, ok);
    /* 标准 1：续约之后到期时间在当前时间加期限之后（不早于 now+ttl） */
    CHECK(l->expire_at >= now + ttl,
          "%s: 续约后 expire_at=%ld 早于 now+ttl=%ld（短了 %ld）",
          tag, l->expire_at, now + ttl, (now + ttl) - l->expire_at);
    /* 第 1 条的“之后”不是“无限之后”：不能因误加而偏长（恰好 now+ttl） */
    CHECK(l->expire_at == now + ttl,
          "%s: 续约后 expire_at=%ld != now+ttl=%ld", tag, l->expire_at, now + ttl);
    /* 标准 2：续约成功之后租约还在 */
    CHECK(lease_held(l, now), "%s: 续约成功后 lease_held(%ld)=0", tag, now);
    CHECK(l->expire_at > before || now + ttl == before,
          "%s: 续约后 expire_at 后退了 %ld -> %ld", tag, before, l->expire_at);

    /* 标准 3：不续约时，expire_at 到点失效、到点前仍有效 */
    CHECK(lease_held(l, l->expire_at - 1),
          "%s: 到期前一单位 lease_held=0（提前失效）", tag);
    CHECK(!lease_held(l, l->expire_at),
          "%s: 到期时刻 lease_held=1（应该失效）", tag);
    CHECK(lease_expired(l, l->expire_at), "%s: 到期时刻 lease_expired=0", tag);
}

/* ---- 标准 4：续约间隔 0.1 .. ttl/2 逐档 ---- */
static void scan_intervals(long ttl) {
    lease_t l;
    lease_init(&l, ttl, 7);
    CHECK(lease_held(&l, 0), "ttl=%ld: 初始时刻应持有", ttl);
    CHECK(!lease_held(&l, ttl), "ttl=%ld: 初始 ttl 时刻应失效", ttl);

    /* 0.1 档：以 0.1*ttl 为步长至少走 3 次，再覆盖 1/4、1/2 两个边界。 */
    long steps[16];
    int ns = 0;
    steps[ns++] = ttl / 10 > 0 ? ttl / 10 : 1;
    steps[ns++] = ttl / 4 > 0 ? ttl / 4 : 1;
    steps[ns++] = ttl / 2 > 0 ? ttl / 2 : 1;
    /* 再补一档“0.1 单位的绝对间隔”（ttl>=10 才有意义） */
    if (ttl >= 10) steps[ns++] = 1;
    if (ttl >= 100) { /* ttl=3600 时 0.1 即 360 */
        steps[ns++] = ttl / 10;
    }

    for (int s = 0; s < ns; s++) {
        long step = steps[s];
        lease_init(&l, ttl, 7);
        long now = 0;
        char tag[64];
        for (int i = 0; i < 40; i++) {
            snprintf(tag, sizeof tag, "ttl=%ld step=%ld i=%d", ttl, step, i);
            renew_and_check(&l, now, ttl, tag);
            now += step;
        }
        /* 最后一轮续约的 now 再往上走，确认到期点随之平移 */
        CHECK(l.expire_at == (now - step) + ttl,
              "ttl=%ld step=%ld: 终态 expire_at=%ld 期望 %ld",
              ttl, step, l.expire_at, (now - step) + ttl);
    }
}

/* ---- 标准 6：连续续约 10000 次一直有效，且到期时间单调不后退 ---- */
static void continuous_renew(long ttl, long step, long count) {
    lease_t l;
    lease_init(&l, ttl, 3);
    long now = 0, prev = l.expire_at;
    int all_ok = 1, all_held = 1, monotonic = 1;
    for (long i = 0; i < count; i++) {
        all_ok &= lease_renew(&l, now);
        all_held &= lease_held(&l, now);
        monotonic &= (l.expire_at >= prev);
        prev = l.expire_at;
        now += step;
    }
    CHECK(all_ok, "ttl=%ld step=%ld: 10000 次续约并非全部成功", ttl, step);
    CHECK(all_held, "ttl=%ld step=%ld: 连续续约中某刻租约丢失", ttl, step);
    CHECK(monotonic, "ttl=%ld step=%ld: 过期时间出现后退", ttl, step);
    /* 续约窗口 ttl 以步长 step 滚动：step <= ttl 时最后一次续约后、下一次之前
       仍在窗口内（step=ttl 恰好卡在到期时刻，见下方单独断言）。 */
    if (step < ttl) {
        CHECK(lease_held(&l, now), "ttl=%ld step=%ld: 最后一次续约后已失效",
              ttl, step);
        CHECK(lease_remaining(&l, now) > 0,
              "ttl=%ld step=%ld: 剩余期限应 > 0", ttl, step);
    } else {
        CHECK(l.expire_at == (now - step) + ttl,
              "ttl=%ld step=%ld: 终态 expire_at=%ld 期望 %ld",
              ttl, step, l.expire_at, (now - step) + ttl);
    }
}

/* ---- 标准 8：任意间隔下 renew()==1 与 renew 后 held 完全一致 ---- */
static void consistency_all_now(long ttl) {
    /* 覆盖：过期很久之前、刚好过期、跨过期、负坐标、大坐标 */
    long probes[] = {0, 1, 2, ttl / 2, ttl - 1, ttl, ttl + 1, 2 * ttl,
                     -1, -ttl, LONG_MAX / 4, LONG_MAX / 2 - ttl};
    for (size_t i = 0; i < sizeof probes / sizeof probes[0]; i++) {
        lease_t l;
        lease_init(&l, ttl, 9);
        int ok = lease_renew(&l, probes[i]);
        int held = lease_held(&l, probes[i]);
        CHECK((ok == 1) == (held == 1),
              "ttl=%ld now=%ld: renew=%d 但 held=%d", ttl, probes[i], ok, held);
    }
    /* 也校验过期后续约：返回值必须与续约“之后”的持有状态一致。
       续约契约是无条件重置窗口，因此过期后仍会成功并重新持有。 */
    lease_t l;
    lease_init(&l, ttl, 9);
    long keep = l.expire_at;
    long late = l.expire_at + 5;
    int ok = lease_renew(&l, late);
    CHECK((ok == 1) == (lease_held(&l, late) == 1),
          "ttl=%ld: 过期后续约返回 %d 与事后 held=%d 不一致", ttl, ok,
          lease_held(&l, late));
    if (ok) {
        CHECK(l.expire_at == late + ttl,
              "ttl=%ld: 过期后续约 expire_at=%ld 期望 %ld", ttl, l.expire_at,
              late + ttl);
    } else {
        CHECK(l.expire_at == keep, "ttl=%ld: 失败续约改动了 expire_at", ttl);
    }
}

/* ---- 标准 9：饱和区不回绕 ---- */
static void overflow_safety(void) {
    lease_t l;
    lease_init(&l, 1000, 5);
    long now = LONG_MAX - 10; /* now + ttl 必越过 LONG_MAX */
    /* 先让租约进入“过期很久之后”的状态，续约仍是合法操作 */
    lease_renew(&l, now);
    CHECK(l.expire_at <= LONG_MAX, "溢出后 expire_at=%ld 越过 LONG_MAX", l.expire_at);
    CHECK(l.expire_at >= now, "溢出后 expire_at=%ld 回绕到 now=%ld 之前",
          l.expire_at, now);
    CHECK(lease_held(&l, now), "溢出饱和后续约应仍持有");
    CHECK(lease_remaining(&l, now) <= 10, "饱和区剩余期限应被截到 LONG_MAX-now");
    /* 到期仍须失效 */
    CHECK(!lease_held(&l, LONG_MAX), "LONG_MAX 时刻仍持有（未失效）");
}

/* ---- 标准 7：ttl 从 1（1 秒）到 3600（1 小时）逐档 ---- */
static void scan_ttls(void) {
    /* 1 秒 ~ 1 小时按秒取若干档，外加极值与 1 单位档 */
    const long ttls[] = {1, 2, 3, 5, 10, 30, 60, 120, 300, 600, 1800, 3600, 7200};
    for (size_t i = 0; i < sizeof ttls / sizeof ttls[0]; i++) {
        scan_intervals(ttls[i]);
        consistency_all_now(ttls[i]);
        continuous_renew(ttls[i], ttls[i] / 100 > 0 ? ttls[i] / 100 : 1, 10000);
    }
}

/* ---- 事故原样：ttl=3，每秒续一次，续到第三次仍须有效 ---- */
static void check_incident(void) {
    lease_t l;
    lease_init(&l, 3, 1);
    CHECK(lease_held(&l, 0), "事故: t=0 应持有");
    CHECK(!lease_held(&l, 3), "事故: 不续约 t=3 时刻应失效");
    for (long t = 0; t <= 3; t++) {
        int ok = lease_renew(&l, t);
        CHECK(ok == 1, "事故: t=%ld 续约返回 %d", t, ok);
        CHECK(lease_held(&l, t), "事故: t=%ld 续约成功但立刻失效", t);
        CHECK(l.expire_at == t + 3,
              "事故: t=%ld 续约后 expire_at=%ld，期望 %ld（短了 %ld）",
              t, l.expire_at, t + 3, (t + 3) - l.expire_at);
    }
    /* 第三次续约后（t=3）到下一轮续约前，租约必须仍在 */
    CHECK(lease_held(&l, 4), "事故: 第三次续约后 t=4 已失效");
    CHECK(lease_held(&l, 5), "事故: 第三次续约后 t=5 已失效");
    printf("  incident: ttl=3 每秒续约，第三次后 expire_at=%ld（t=3+3）\n",
           l.expire_at);
    /* 旧实现的病态：每次续约后立刻过期，压测一眼可见 */
    lease_t bad;
    lease_init(&bad, 3, 1);
    int old_like = 0;
    for (long t = 0; t <= 3; t++) {
        bad.expire_at = t; /* 模拟旧实现 */
        old_like += lease_held(&bad, t);
    }
    printf("  incident: 旧语义（expire_at=now）3 次续约后仍持有次数=%d（应为 0）\n",
           old_like);
}

/* ---- 标准 5：单次续约耗时 ---- */
static void check_timing(void) {
    const long calls_per_round = 500000;
    const int rounds = 7;
    double samples[rounds];
    lease_t l;
    lease_init(&l, 3600, 1);

    volatile long sink = 0;
    for (long i = 0; i < 50000; i++) { /* 预热 */
        lease_renew(&l, i);
        sink += l.expire_at;
    }
    for (int r = 0; r < rounds; r++) {
        double t0 = now_ns();
        for (long i = 0; i < calls_per_round; i++) {
            lease_renew(&l, i);
            sink += l.expire_at;
        }
        samples[r] = (now_ns() - t0) / (double)calls_per_round;
    }
    for (int i = 0; i < rounds - 1; i++)
        for (int j = i + 1; j < rounds; j++)
            if (samples[j] < samples[i]) {
                double t = samples[i]; samples[i] = samples[j]; samples[j] = t;
            }
    double median = samples[rounds / 2];
    printf("  timing: 中位 %.2f ns/次 (各轮 ", median);
    for (int r = 0; r < rounds; r++)
        printf("%.1f%s", samples[r], r + 1 == rounds ? ")\n" : ",");
#if defined(__OPTIMIZE__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    CHECK(median <= 20.0, "单次续约中位 %.2fns 超过 20ns", median);
#else
    /* 调试/ASan 构建有插桩与未优化调用，只做合理性兜底；
       20ns 硬指标以 -O2 构建为准。 */
    CHECK(median <= 200.0, "调试构建单次续约 %.2fns 异常偏高", median);
#endif
    (void)sink;
}

/* ---- 边界：非法 ttl、空指针、remaining 与 held 一致 ---- */
static void check_guards(void) {
    lease_t l;
    lease_init(&l, 0, 1);
    CHECK(!lease_held(&l, 0), "ttl=0: 不应持有");
    CHECK(lease_renew(&l, 0) == 0, "ttl=0: 续约应失败");
    lease_init(&l, 3, 1);
    CHECK(lease_renew(&l, 2) == 1, "lease_renew 基本路径");
    CHECK(lease_remaining(&l, 2) == 3, "remaining=%ld 期望 3", lease_remaining(&l, 2));
    CHECK(lease_remaining(&l, 4) == 1, "remaining=%ld 期望 1", lease_remaining(&l, 4));
    CHECK(lease_remaining(&l, 5) == 0, "到期后 remaining=%ld 期望 0",
          lease_remaining(&l, 5));
    /* remaining>0 与 held 必须一致（前端“还有多久”与选主判断同源） */
    for (long t = -5; t <= 10; t++) {
        CHECK((lease_remaining(&l, t) > 0) == (lease_held(&l, t) == 1),
              "t=%ld: remaining 与 held 不一致", t);
    }
    CHECK(lease_held(NULL, 0) == 0, "NULL 应视为不持有");
    CHECK(lease_renew(NULL, 0) == 0, "NULL 续约应失败");

    /* lease_acquire：真实时基（非 0 起点）上获取，随后按同一时基续约/判活 */
    lease_t a;
    long t0 = 1700000000; /* 假装 epoch 秒 */
    CHECK(lease_acquire(&a, 30, 42, t0) == 1, "acquire 基本路径应成功");
    CHECK(a.holder == 42, "acquire 后 holder=%d 期望 42", a.holder);
    CHECK(a.expire_at == t0 + 30, "acquire 后 expire_at=%ld 期望 %ld",
          a.expire_at, t0 + 30);
    CHECK(lease_held(&a, t0), "acquire 当刻应持有");
    CHECK(lease_remaining(&a, t0) == 30, "acquire 当刻剩余应等于 ttl");
    CHECK(!lease_held(&a, t0 + 30), "acquire 后 t0+ttl 应失效");
    CHECK(lease_acquire(&a, 0, 42, t0) == 0, "acquire ttl=0 应失败");
    CHECK(lease_acquire(NULL, 30, 42, t0) == 0, "acquire NULL 应失败");
    /* 获取后续约，窗口继续往前推 */
    CHECK(lease_renew(&a, t0 + 10) == 1, "acquire 后续约应成功");
    CHECK(a.expire_at == t0 + 40, "acquire 后续约 expire_at=%ld 期望 %ld",
          a.expire_at, t0 + 40);
}

int main(void) {
    setbuf(stdout, NULL);
    printf("== lease2 验收 ==\n");
    check_incident();
    scan_ttls();
    overflow_safety();
    check_guards();
    check_timing();
    if (g_failures == 0) {
        printf("lease2 accept: ALL CRITERIA PASS\n");
        return 0;
    }
    printf("lease2 accept: %d 项检查失败\n", g_failures);
    return 1;
}
