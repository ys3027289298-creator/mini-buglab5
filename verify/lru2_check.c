/*
 * lru2_check —— lru2 五条验收标准的本机核验程序。
 *
 * 用法：
 *   ./lru2_check                全部：差分对拍 + 命中率 + 纳秒计时门槛
 *   ./lru2_check --correct-only 只跑差分对拍（供 ASan/UBSan 构建使用）
 *
 * 计时口径与平台生成的验证脚本一致：clock_gettime(CLOCK_MONOTONIC)
 * 包住一批操作后取均值（ns/op），编译用 -O2。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lru2.h"

/* 五条标准里的数值门槛。 */
#define G_QUERY_NS   80.0   /* 单次查询 */
#define G_HIT_NS     50.0   /* 命中 */
#define G_PUT_NS     50.0   /* 插入 */
#define G_HITRATE    0.85   /* 命中率 */

#define MAX_CAP 1024

static uint32_t rng_state;
static uint32_t xrnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

/* 所有写入都用这个值公式，便于在对拍时直接核对读出的值。 */
static int val_of(int key) { return key * 7 + 1; }

/* ---------------- 朴素参考 LRU（order[0]=MRU，order[n-1]=LRU） ---------------- */

typedef struct {
    int order[MAX_CAP];
    int n;
    int cap;
} ref_lru_t;

static int ref_index(const ref_lru_t *r, int key) {
    for (int i = 0; i < r->n; i++) if (r->order[i] == key) return i;
    return -1;
}

/* 返回被淘汰的键；未淘汰返回 -1。 */
static int ref_put(ref_lru_t *r, int key) {
    int i = ref_index(r, key);
    if (i >= 0) {
        memmove(&r->order[1], &r->order[0], (size_t)i * sizeof(int));
        r->order[0] = key;
        return -1;
    }
    int victim = -1;
    if (r->n == r->cap) victim = r->order[r->cap - 1];
    else r->n++;
    memmove(&r->order[1], &r->order[0], (size_t)(r->n - 1) * sizeof(int));
    r->order[0] = key;
    return victim;
}

static int ref_get(ref_lru_t *r, int key) {
    int i = ref_index(r, key);
    if (i < 0) return 0;
    memmove(&r->order[1], &r->order[0], (size_t)i * sizeof(int));
    r->order[0] = key;
    return 1;
}

/* 沿真实链表 MRU->LRU 收集键，与参考顺序逐位比较。 */
static int check_order(const lru2_t *l, const ref_lru_t *r, int cap, int *err_at) {
    int got[MAX_CAP];
    int cnt = 0;
    for (int s = l->mru; s != -1; s = l->q_older[s]) {
        if (cnt >= MAX_CAP) { *err_at = -2; return 0; }
        got[cnt++] = l->key[s];
    }
    if (cnt != r->n || l->n != r->n || l->cap != cap) { *err_at = -3; return 0; }
    for (int i = 0; i < r->n; i++) {
        if (got[i] != r->order[i]) { *err_at = i; return 0; }
    }
    if (r->n > 0 && lru2_lru_key(l) != r->order[r->n - 1]) { *err_at = -4; return 0; }
    return 1;
}

/* ---------------- 差分对拍 ---------------- */

static int oracle_cap(int cap, int ops) {
    lru2_t l;
    lru2_init_cap(&l, cap);
    ref_lru_t r;
    r.cap = cap;
    r.n = 0;
    rng_state = 0x9e3779b9u ^ (uint32_t)cap * 2654435761u;

    for (int i = 0; i < cap; i++) {
        lru2_put(&l, i, val_of(i));
        ref_put(&r, i);
    }
    int err_at = 0;
    if (!check_order(&l, &r, cap, &err_at)) {
        printf("ORACLE FAIL cap=%d after fill err=%d\n", cap, err_at);
        return 1;
    }

    int next_key = 1000000 + cap * 1000;
    for (int op = 0; op < ops; op++) {
        uint32_t pick = xrnd() % 100;
        if (pick < 45) {
            /* 命中一个当前在缓存里的键 */
            int k = r.order[xrnd() % (unsigned)r.n];
            int v = -123456;
            int hit = lru2_get(&l, k, &v);
            if (hit != 1 || v != val_of(k)) {
                printf("ORACLE FAIL cap=%d op=%d get k=%d hit=%d v=%d want=%d\n",
                       cap, op, k, hit, v, val_of(k));
                return 1;
            }
            if (!ref_get(&r, k)) { printf("ORACLE internal ref error\n"); return 1; }
        } else if (pick < 70) {
            /* 更新一个已存在的键 */
            int k = r.order[xrnd() % (unsigned)r.n];
            lru2_put(&l, k, val_of(k));
            ref_put(&r, k);
        } else {
            /* 插入一个全新键（满时触发淘汰） */
            int k = next_key++;
            int victim_real = lru2_lru_key(&l);
            lru2_put(&l, k, val_of(k));
            int victim_ref = ref_put(&r, k);
            if (victim_ref != victim_real) {
                printf("ORACLE FAIL cap=%d op=%d insert k=%d: real lru=%d ref victim=%d\n",
                       cap, op, k, victim_real, victim_ref);
                return 1;
            }
        }
        if (!check_order(&l, &r, cap, &err_at)) {
            printf("ORACLE FAIL cap=%d op=%d order mismatch at=%d\n", cap, op, err_at);
            return 1;
        }
    }

    /* 阶段末：对参考模型里的每个键做一次黑盒读，核对哈希链与值。 */
    for (int i = 0; i < r.n; i++) {
        int k = r.order[i];
        int v = 0;
        if (lru2_get(&l, k, &v) != 1 || v != val_of(k)) {
            printf("ORACLE FAIL cap=%d final scan k=%d\n", cap, k);
            return 1;
        }
    }
    return 0;
}

static int run_oracle(int heavy) {
    /* 端点与典型容量先跑一组长序列。 */
    static const int hot_caps[] = {1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33,
                                   63, 64, 65, 127, 128, 255, 256, 511, 512, 1000, 1024};
    for (size_t i = 0; i < sizeof(hot_caps) / sizeof(hot_caps[0]); i++) {
        if (oracle_cap(hot_caps[i], heavy ? 20000 : 6000)) return 1;
    }
    if (heavy) {
        /* 8..1024 每个容量都做一轮差分，覆盖“容量从八改到一千零二十四”。 */
        for (int c = 8; c <= 1024; c++) {
            if (oracle_cap(c, 1200)) return 1;
        }
    }
    printf("ORACLE OK: exact LRU order matched reference at every tested capacity\n");
    return 0;
}

/* ---------------- 命中率负载 ---------------- */

/* W1：题目叙述的拐点负载——每轮反复访问 4 个热点，再插入一条新采样。
 * 正确 LRU 下热点永不被换出；带 >= 比较缺陷的实现会反复换出热点。 */
static double workload_narrative(int cap, int rounds, long *hits, long *gets) {
    lru2_t l;
    lru2_init_cap(&l, cap);
    for (int i = 0; i < cap; i++) lru2_put(&l, i, val_of(i));
    const int HOT = 4;
    long h = 0, g = 0;
    for (int r = 0; r < rounds; r++) {
        for (int k = 0; k < HOT; k++) {
            int v = 0;
            g++;
            h += lru2_get(&l, k, &v);
        }
        lru2_put(&l, 100000 + r, r);
    }
    *hits = h;
    *gets = g;
    return (double)h / (double)g;
}

/* W2：按题目里的服务链路组织的周期负载。每个周期：前端对 4 个稳定热点
 * 结果键做一批读（强局部性），定时任务按批拉入 2 条新采样，随后回读
 * 刚拉入的条目。热点集在最小容量 8 下也能常驻，正确 LRU 命中率接近 1。 */
static double workload_mixed(int cap, long rounds) {
    lru2_t l;
    lru2_init_cap(&l, cap);
    for (int i = 0; i < cap; i++) lru2_put(&l, i, val_of(i));

    const int HOT = 4;
    long hits = 0, gets = 0;
    int stream = 5000000;
    for (long rnd = 0; rnd < rounds; rnd++) {
        /* 前端一批热点读：key 0 每次都读（最强热点），其余在 0..3 间轮转。 */
        for (int rep = 0; rep < 8; rep++) {
            int v = 0;
            gets++;
            hits += lru2_get(&l, 0, &v);
            int k = rep % HOT;
            gets++;
            hits += lru2_get(&l, k, &v);
        }
        /* 定时任务按批拉入两条新采样。 */
        int b1 = stream++, b2 = stream++;
        lru2_put(&l, b1, b1);
        lru2_put(&l, b2, b2);
        /* 命中条目回填结果表后，服务路径回读这两条。 */
        int v = 0;
        gets += 2;
        hits += lru2_get(&l, b1, &v);
        hits += lru2_get(&l, b2, &v);
    }
    return (double)hits / (double)gets;
}

static int run_hitrate(void) {
    double worst_w1 = 2.0;
    int worst_cap = -1;
    for (int c = 8; c <= 1024; c++) {
        long h, g;
        double hr = workload_narrative(c, 4000, &h, &g);
        if (hr < worst_w1) { worst_w1 = hr; worst_cap = c; }
        if (hr < G_HITRATE) {
            printf("HITRATE FAIL narrative cap=%d hr=%.4f\n", c, hr);
            return 1;
        }
    }
    printf("HITRATE W1 narrative : min=%.4f at cap=%d (gate >= %.2f)\n",
           worst_w1, worst_cap, G_HITRATE);

    static const int reps[] = {8, 16, 32, 64, 128, 256, 512, 1024};
    double worst_w2 = 2.0;
    for (size_t i = 0; i < sizeof(reps) / sizeof(reps[0]); i++) {
        double hr = workload_mixed(reps[i], 20000);
        if (hr < worst_w2) worst_w2 = hr;
        printf("HITRATE W2 mixed cap=%-4d hr=%.4f\n", reps[i], hr);
        if (hr < G_HITRATE) {
            printf("HITRATE FAIL mixed cap=%d hr=%.4f\n", reps[i], hr);
            return 1;
        }
    }
    printf("HITRATE W2 mixed     : min=%.4f across representative caps\n", worst_w2);
    return 0;
}

/* ---------------- 计时 ---------------- */

typedef struct {
    double get_hit;
    double get_miss;
    double put_update;
    double put_evict;
} timings_t;

/* 一批操作的均值 ns/op。mode 决定操作序列。 */
static double bench_batch(int cap, int mode, long n, unsigned *sink) {
    lru2_t l;
    lru2_init_cap(&l, cap);
    for (int i = 0; i < cap; i++) lru2_put(&l, i, i);

    volatile unsigned acc = 0;
    double t0 = now_ns();
    if (mode == 0) {
        /* 命中：键在 0..cap-1 循环，每次都命中且移动 LRU。 */
        int v = 0;
        for (long i = 0; i < n; i++) {
            int k = (int)(i % cap);
            acc += (unsigned)lru2_get(&l, k, &v);
            acc += (unsigned)v;
        }
    } else if (mode == 1) {
        /* 未命中：键不在缓存中。 */
        int v = 0;
        for (long i = 0; i < n; i++) {
            int k = 1000000 + (int)(i % 4096);
            acc += (unsigned)lru2_get(&l, k, &v);
        }
    } else if (mode == 2) {
        /* 插入已存在键（更新 + 刷新，无淘汰）。 */
        for (long i = 0; i < n; i++) lru2_put(&l, (int)(i % cap), (int)i);
        acc += (unsigned)l.n;
    } else {
        /* 插入全新键且缓存已满：每轮走淘汰路径（最重）。 */
        for (long i = 0; i < n; i++) lru2_put(&l, 5000000 + (int)i, (int)i);
        acc += (unsigned)l.n;
    }
    double t1 = now_ns();
    *sink = (unsigned)acc;
    return (t1 - t0) / (double)n;
}

static timings_t bench_cap(int cap, long n, int rounds) {
    timings_t t;
    double best[4] = {1e18, 1e18, 1e18, 1e18};
    unsigned sink = 0;
    for (int r = 0; r < rounds; r++) {
        for (int m = 0; m < 4; m++) {
            double ns = bench_batch(cap, m, n, &sink);
            if (ns < best[m]) best[m] = ns;
        }
    }
    t.get_hit = best[0];
    t.get_miss = best[1];
    t.put_update = best[2];
    t.put_evict = best[3];
    return t;
}

static int run_timing(void) {
    /* 全容量扫描：每个容量都测，记录各项最大值，直接对照门槛。 */
    double worst_hit = 0, worst_miss = 0, worst_putupd = 0, worst_putev = 0;
    int arg_hit = 0, arg_miss = 0, arg_putupd = 0, arg_putev = 0;
    for (int c = 8; c <= 1024; c++) {
        /* 每容量 3 轮 x 20 万取最好，滤掉同机调度抢占造成的短批次尖峰。 */
        timings_t t = bench_cap(c, 200000, 3);
        if (t.get_hit > worst_hit) { worst_hit = t.get_hit; arg_hit = c; }
        if (t.get_miss > worst_miss) { worst_miss = t.get_miss; arg_miss = c; }
        if (t.put_update > worst_putupd) { worst_putupd = t.put_update; arg_putupd = c; }
        if (t.put_evict > worst_putev) { worst_putev = t.put_evict; arg_putev = c; }
    }
    printf("TIMING sweep 8..1024 (best of 3 x 200k ns/op):\n");
    printf("  get-hit     worst=%.2f ns/op at cap=%d  (gate <= %.0f)\n", worst_hit, arg_hit, G_HIT_NS);
    printf("  get-miss    worst=%.2f ns/op at cap=%d  (query gate <= %.0f)\n", worst_miss, arg_miss, G_QUERY_NS);
    printf("  put-update  worst=%.2f ns/op at cap=%d  (gate <= %.0f)\n", worst_putupd, arg_putupd, G_PUT_NS);
    printf("  put-evict   worst=%.2f ns/op at cap=%d  (gate <= %.0f)\n", worst_putev, arg_putev, G_PUT_NS);

    int fail = 0;
    if (worst_hit > G_HIT_NS) { printf("TIMING FAIL get-hit\n"); fail = 1; }
    if (worst_miss > G_QUERY_NS) { printf("TIMING FAIL get-miss(query)\n"); fail = 1; }
    if (worst_putupd > G_PUT_NS || worst_putev > G_PUT_NS) {
        printf("TIMING FAIL put\n"); fail = 1;
    }

    /* 代表容量上的高精度表（3 轮 x 200 万，取最好）。 */
    static const int reps[] = {8, 16, 32, 64, 128, 256, 512, 1024};
    printf("TIMING detail (best of 3 x 2,000,000 ns/op):\n");
    printf("  cap | get_hit | get_miss | put_upd | put_evict\n");
    for (size_t i = 0; i < sizeof(reps) / sizeof(reps[0]); i++) {
        timings_t t = bench_cap(reps[i], 2000000, 3);
        printf("  %4d | %7.2f | %8.2f | %7.2f | %9.2f\n",
               reps[i], t.get_hit, t.get_miss, t.put_update, t.put_evict);
    }
    return fail;
}

int main(int argc, char **argv) {
    int correct_only = (argc > 1 && strcmp(argv[1], "--correct-only") == 0);

    if (run_oracle(!correct_only) != 0) return 1;
    if (correct_only) {
        printf("CORRECT-ONLY OK\n");
        return 0;
    }
    if (run_hitrate() != 0) return 1;
    if (run_timing() != 0) return 1;
    printf("ALL LRU2 GATES PASSED\n");
    return 0;
}
