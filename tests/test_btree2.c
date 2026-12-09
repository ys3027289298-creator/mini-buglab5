/*
 * test_btree2.c —— 有序节点（btree2）八道门验收套件。
 *
 * 对应题目里的八条目标：
 *   G1 题述事故：容量 4 插五个键，第五个必须失败，第一个（含上层去重
 *      链路里被“挤掉后重插”的那个）不丢、去重表不出现重复行；
 *   G2 任意时刻键数 <= 容量，且 bnode_count() 与实际相符；
 *   G3 满员后新键插入返回失败且节点状态零改变，已有键一个不丢；
 *   G4 单次插入中位数 <= 50ns（-O2 权威计时；消毒/-O0 构建只记录不判定）；
 *   G5 连续插入 1000 个键后每个都能查到、有序且只出现一次，重放不产生重复；
 *   G6 容量从 4 到 1024 每一档都满足 G1-G3（逐档全扫，含逐键计数）；
 *   G7 键量从 1 到 1000000 的阶梯每一档都满足“可查 + 不超容量”；
 *   G8 压满之前与压满之后报出的键数都与实际相符（含 clear 复用与 NULL 防御）；
 *   G9 随机操作压测（重复键/满员/查找混合），不变量全程成立。
 *
 * 用法：
 *   ./test_btree2          跑全部门（计时门按构建方式决定严格/软判定）
 *   ./test_btree2 perf     只跑计时门，且强制按 50ns 严格判定（供 -O2 记录）
 * 输出末尾固定一行 verdict=PASS / verdict=FAIL；失败时进程退出码非 0。
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>

#include "btree2.h"

/* ------------------------------------------------------------------ */
/* 最小断言框架                                                        */
/* ------------------------------------------------------------------ */

static int g_checks = 0;
static int g_failures = 0;
static int g_perf_force_strict = 0;

static void check(int cond, const char *what) {
    g_checks++;
    if (!cond) {
        g_failures++;
        printf("    FAIL: %s\n", what);
    }
}

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1.0e9 + (double)ts.tv_nsec;
}

static uint32_t xr32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* 计时门是否按 50ns 权威闸门严格判定：
 * 显式 perf 子命令强制；否则只在“非消毒 + 优化编译(-O1 及以上)”时严格，
 * ASan/UBSan 与 -O0 调试构建只测量、记录，不据此判失败。 */
static int perf_is_strict(void) {
    if (g_perf_force_strict)
        return 1;
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    return 0;
#elif defined(__OPTIMIZE__)
    return 1;
#else
    return 0;
#endif
}

/* ------------------------------------------------------------------ */
/* 上层去重表模型：模拟“键落数据库的节点表 / 去重表”这一侧            */
/* ------------------------------------------------------------------ */

typedef struct {
    int *row;
    int n;
    int cap;
} dtable_t;

static void dt_init(dtable_t *d, int cap) {
    d->row = (int *)malloc((size_t)cap * sizeof(int));
    d->n = 0;
    d->cap = cap;
}

static void dt_free(dtable_t *d) {
    free(d->row);
    d->row = NULL;
    d->n = 0;
    d->cap = 0;
}

/* 去重表追加一行；已存在返回 0，新行返回 1，表满返回 -1。 */
static int dt_add(dtable_t *d, int key) {
    for (int i = 0; i < d->n; i++)
        if (d->row[i] == key)
            return 0;
    if (d->n >= d->cap)
        return -1;
    d->row[d->n++] = key;
    return 1;
}

static int dt_has(const dtable_t *d, int key) {
    for (int i = 0; i < d->n; i++)
        if (d->row[i] == key)
            return 1;
    return 0;
}

/* 上层按节点去重的入库路径：
 * 节点记得这个键 -> 不再落库；节点是新键且插入成功 -> 写去重表；
 * 节点满且是新键 -> 返回 -1，失败必须上抛，绝不能靠挤掉旧键“腾位”。 */
static int upper_ingest(bnode_t *node, dtable_t *dt, int key) {
    if (bnode_find(node, key) >= 0)
        return 0;
    if (bnode_insert(node, key) != 1)
        return -1;
    return dt_add(dt, key);
}

/* ------------------------------------------------------------------ */
/* G1：题述事故的逐键复现 + 去重链路后果                               */
/* ------------------------------------------------------------------ */

static void gate_incident(void) {
    printf("G1 题述事故：cap=4 插五个键，第五个被拒、第一个不丢、去重表无重复\n");

    /* 序列 A：升序 1..5 —— 第一个插入的键 1 同时是排序后的第一个，
     * 正是题面“第五个插进去之后第一个查不到”的签名。 */
    {
        bnode_t n;
        check(bnode_init(&n, BK) == 0, "bnode_init(cap=4) 成功");
        check(bnode_cap(&n) == 4, "容量报 4");
        check(bnode_count(&n) == 0, "初始键数 0");

        int rc[6];
        rc[0] = bnode_insert(&n, 1);
        rc[1] = bnode_insert(&n, 2);
        rc[2] = bnode_insert(&n, 3);
        rc[3] = bnode_insert(&n, 4);
        rc[4] = bnode_insert(&n, 5); /* 第五个：容量已满 */
        check(rc[0] == 1 && rc[1] == 1 && rc[2] == 1 && rc[3] == 1,
              "前四个键插入均成功");
        check(rc[4] == 0, "第五个新键(5)插入返回失败 0");
        check(bnode_count(&n) == 4, "节点报出键数仍为 4");

        check(bnode_find(&n, 1) == 0, "第一个键 1 仍可查到且在下标 0");
        check(bnode_find(&n, 2) == 1, "键 2 在下标 1");
        check(bnode_find(&n, 3) == 2, "键 3 在下标 2");
        check(bnode_find(&n, 4) == 3, "键 4 在下标 3");
        check(bnode_find(&n, 5) == -1, "被拒键 5 查不到");
        check(bnode_contains(&n, 1) == 1, "bnode_contains(1)=1");

        int snap[BK];
        memcpy(snap, n.key, sizeof(snap));
        check(bnode_insert(&n, 99) == 0, "满员后任意新键(99)被拒");
        check(memcmp(snap, n.key, sizeof(snap)) == 0,
              "被拒插入后 key 数组逐字节不变");
        check(bnode_count(&n) == 4, "被拒后键数仍为 4");

        check(bnode_insert(&n, 1) == 1, "对已存在键 1 重复插入幂等返回 1");
        check(bnode_count(&n) == 4, "重复插入不增加键数");
        check(bnode_find(&n, 1) == 0, "重复插入后键 1 位置不变");
        bnode_free(&n);
        check(n.key == NULL && n.n == 0 && n.cap == 0, "bnode_free 复位字段");
    }

    /* 序列 B：原仓库自带演示的降序序列 10,8,6,4,2,0（六次尝试）。 */
    {
        bnode_t n;
        bnode_init(&n, BK);
        int accepted = 0;
        int seq[] = {10, 8, 6, 4, 2, 0};
        for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++)
            accepted += (bnode_insert(&n, seq[i]) == 1);
        check(accepted == 4, "降序序列只有前四个(10,8,6,4)被接受");
        check(n.n == 4, "降序序列后 n=4");
        int expect[] = {4, 6, 8, 10};
        int sorted_ok = 1;
        for (int i = 0; i < 4; i++)
            if (n.key[i] != expect[i]) sorted_ok = 0;
        check(sorted_ok, "节点内升序为 4,6,8,10");
        check(bnode_find(&n, 10) == 3, "首个插入的键 10 仍在（下标 3）");
        check(bnode_find(&n, 2) == -1 && bnode_find(&n, 0) == -1,
              "第五、六个键 2、0 被拒且查不到");
        bnode_free(&n);
    }

    /* 序列 C：题述完整业务链路——五个键进来，第一个在“缺陷版”里会被挤掉，
     * 之后它被重插一次；正确实现下第五个直接失败、重插命中，去重表只有四行。 */
    {
        bnode_t node;
        dtable_t dt;
        bnode_init(&node, BK);
        dt_init(&dt, 16);

        int stream[] = {1, 2, 3, 4, 5, 1}; /* 最后一个 1 是被挤掉后的重插 */
        int ingest_rc[6];
        for (int i = 0; i < 6; i++)
            ingest_rc[i] = upper_ingest(&node, &dt, stream[i]);

        check(ingest_rc[0] == 1 && ingest_rc[1] == 1 &&
              ingest_rc[2] == 1 && ingest_rc[3] == 1,
              "前四个键正常进入去重表");
        check(ingest_rc[4] == -1, "第五个键 5 遇容量满，失败上抛（不挤旧键）");
        check(ingest_rc[5] == 0, "重插键 1 被节点命中，不再落库");
        check(dt.n == 4, "去重表只有 4 行（缺陷链路下会多出键 1 的重复行）");
        check(dt_has(&dt, 1) && dt_has(&dt, 2) &&
              dt_has(&dt, 3) && dt_has(&dt, 4),
              "去重表包含键 1..4");
        check(!dt_has(&dt, 5), "被拒的键 5 没有落库");
        int dup = 0;
        for (int i = 0; i < dt.n; i++)
            for (int j = i + 1; j < dt.n; j++)
                if (dt.row[i] == dt.row[j]) dup = 1;
        check(!dup, "去重表无重复行");
        check(bnode_count(&node) == 4 && bnode_find(&node, 1) == 0,
              "节点键数 4 且键 1 始终可查");

        dt_free(&dt);
        bnode_free(&node);
    }
}

/* ------------------------------------------------------------------ */
/* G5：连续一千个键，每个可查、有序、只出现一次，重放幂等            */
/* ------------------------------------------------------------------ */

static void gate_thousand(void) {
    printf("G5 连续插入 1000 个键（cap=1024）：全可查、严格升序、仅一次\n");
    enum { M = 1000, CAP = 1024 };
    int perm[M];
    uint32_t seed = 0xA17E5u;
    for (int i = 0; i < M; i++) perm[i] = i;
    for (int i = M - 1; i > 0; i--) {
        int j = (int)(xr32(&seed) % (uint32_t)(i + 1));
        int t = perm[i]; perm[i] = perm[j]; perm[j] = t;
    }

    bnode_t n;
    bnode_init(&n, CAP);
    int ok = 0;
    for (int i = 0; i < M; i++)
        ok += (bnode_insert(&n, perm[i]) == 1);
    check(ok == M, "1000 个不同键全部插入成功");
    check(bnode_count(&n) == M, "键数报 1000");

    int ordered = 1;
    for (int i = 1; i < n.n; i++)
        if (n.key[i - 1] >= n.key[i]) ordered = 0;
    check(ordered, "节点内严格升序、无重复槽位");

    int find_ok = 1, index_ok = 1;
    for (int i = 0; i < M; i++) {
        int idx = bnode_find(&n, perm[i]);
        if (idx < 0 || n.key[idx] != perm[i]) find_ok = 0;
        /* 插入的正是 0..999 的排列，排序后下标应等于键值。 */
        if (bnode_find(&n, i) != i) index_ok = 0;
    }
    check(find_ok, "1000 个键逐个都能查到且取回的就是该键");
    check(index_ok, "每个键的有序下标与键值一致（0..999 各就各位）");

    /* 整批重放一遍：全部幂等，计数与顺序不变。 */
    int replay_ok = 1;
    for (int i = 0; i < M; i++)
        if (bnode_insert(&n, perm[i]) != 1) replay_ok = 0;
    check(replay_ok, "1000 个键重插全部幂等返回 1");
    check(bnode_count(&n) == M, "重放后键数仍是 1000（没有重复条目）");
    ordered = 1;
    for (int i = 1; i < n.n; i++)
        if (n.key[i - 1] >= n.key[i]) ordered = 0;
    check(ordered, "重放后仍严格升序");
    bnode_free(&n);

    /* 端到端去重：两轮流式灌入（每键再来一遍），去重表恰好 1000 行。 */
    {
        bnode_t node;
        dtable_t dt;
        bnode_init(&node, CAP);
        dt_init(&dt, 2048);
        int rows_first = 0, rows_second = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < M; i++) {
                int rc = upper_ingest(&node, &dt, perm[i]);
                if (pass == 0 && rc == 1) rows_first++;
                if (pass == 1 && rc == 0) rows_second++;
            }
        }
        check(rows_first == M, "首轮 1000 键全部落去重表");
        check(rows_second == M, "次轮 1000 次重放全部被节点去重命中");
        check(dt.n == M, "去重表最终恰好 1000 行");
        int unique = 1;
        for (int i = 0; i < dt.n; i++)
            for (int j = i + 1; j < dt.n; j++)
                if (dt.row[i] == dt.row[j]) unique = 0;
        check(unique, "去重表 1000 行键互不相同");
        check(bnode_count(&node) == M, "节点键数 1000，与去重表行数一致");
        dt_free(&dt);
        bnode_free(&node);
    }
}

/* ------------------------------------------------------------------ */
/* G6：容量 4..1024 每一档全扫                                         */
/* ------------------------------------------------------------------ */

static void gate_capacity_sweep(void) {
    printf("G6 容量 4..1024 每一档：填满/逐键计数/全查/满员拒绝/无副作用\n");
    int caps = 0;
    for (int c = BK; c <= 1024; c++) {
        caps++;
        bnode_t n;
        if (bnode_init(&n, c) != 0) {
            check(0, "init 失败");
            continue;
        }

        /* 降序插入：每次都触发最长的右移路径，最容易暴露挪位越界/丢键。 */
        for (int k = c - 1; k >= 0; k--) {
            int before = n.n;
            int rc = bnode_insert(&n, k);
            if (rc != 1 || n.n != before + 1 || bnode_count(&n) != n.n) {
                check(0, "降序插入与逐键计数异常");
                bnode_free(&n);
                break;
            }
        }

        check(n.n == c && bnode_count(&n) == c && bnode_cap(&n) == c,
              "满员后 n/count/cap 三者一致");

        int all_found = 1;
        for (int k = 0; k < c; k++) {
            int idx = bnode_find(&n, k);
            if (idx != k || n.key[idx] != k) { all_found = 0; break; }
        }
        check(all_found, "该档全部键可查且有序下标正确");
        check(bnode_find(&n, 0) == 0, "该档第一个键(0)未被挤掉、位于下标 0");

        int snap[1024];
        memcpy(snap, n.key, (size_t)c * sizeof(int));
        check(bnode_insert(&n, c + 100000) == 0, "满员新键被拒");
        check(memcmp(snap, n.key, (size_t)c * sizeof(int)) == 0,
              "拒绝后内容不变");
        check(n.n == c, "拒绝后键数不超过容量且等于容量");
        check(bnode_insert(&n, 0) == 1 && n.n == c, "满员时重复键幂等");
        bnode_free(&n);
    }
    check(caps == 1024 - BK + 1, "实际扫过 4..1024 共 1021 档");

    /* 若干档再用随机排列插入，覆盖二分定位的随机落点。 */
    int spot[] = {4, 5, 7, 16, 31, 64, 127, 256, 511, 1024};
    uint32_t seed = 0xC0FFEEu;
    for (size_t s = 0; s < sizeof(spot) / sizeof(spot[0]); s++) {
        int c = spot[s];
        int *perm = (int *)malloc((size_t)c * sizeof(int));
        for (int i = 0; i < c; i++) perm[i] = i;
        for (int i = c - 1; i > 0; i--) {
            int j = (int)(xr32(&seed) % (uint32_t)(i + 1));
            int t = perm[i]; perm[i] = perm[j]; perm[j] = t;
        }
        bnode_t n;
        bnode_init(&n, c);
        int ok = 1;
        for (int i = 0; i < c; i++)
            if (bnode_insert(&n, perm[i]) != 1) ok = 0;
        check(ok && n.n == c, "随机排列全部插入");
        int good = 1;
        for (int k = 0; k < c; k++)
            if (bnode_find(&n, k) != k) good = 0;
        check(good, "随机排列后每个键可查且就位");
        bnode_free(&n);
        free(perm);
    }
}

/* ------------------------------------------------------------------ */
/* G7：键量阶梯 1 .. 1,000,000                                         */
/* ------------------------------------------------------------------ */

static void gate_scale(void) {
    printf("G7 键量阶梯 1..1000000：每档全键可查且键数 <= 容量\n");
    static const int ladder[] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
        24, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024,
        2048, 4096, 8192, 16384, 32768, 65536, 131072, 262144,
        524288, 1000000, 1048576
    };
    for (size_t li = 0; li < sizeof(ladder) / sizeof(ladder[0]); li++) {
        int N = ladder[li];
        bnode_t n;
        if (bnode_init(&n, N) != 0) { check(0, "大容量 init 失败"); continue; }

        int count_step_ok = 1;
        for (int k = 0; k < N; k++) {
            if (bnode_insert(&n, k) != 1) { count_step_ok = 0; break; }
            if (n.n != k + 1) { count_step_ok = 0; break; }
        }
        check(count_step_ok, "阶梯档插入过程逐键计数正确");
        check(bnode_count(&n) == N && n.n <= n.cap, "键数等于 N 且不超容量");

        int all_found = 1;
        for (int k = 0; k < N; k++) {
            if (bnode_find(&n, k) != k) { all_found = 0; break; }
        }
        check(all_found, "该档全部键（含端点 1000000）逐个可查");
        check(bnode_insert(&n, N) == 0 && n.n == N, "该档满员后新键被拒、计数不变");
        bnode_free(&n);
    }

    /* 随机顺序在 4096 规模上同样成立（大规模随机挪位代价高，故到此档）。 */
    {
        const int N = 4096;
        int *perm = (int *)malloc((size_t)N * sizeof(int));
        uint32_t seed = 0x5CA1AB1Eu;
        for (int i = 0; i < N; i++) perm[i] = i;
        for (int i = N - 1; i > 0; i--) {
            int j = (int)(xr32(&seed) % (uint32_t)(i + 1));
            int t = perm[i]; perm[i] = perm[j]; perm[j] = t;
        }
        bnode_t n;
        bnode_init(&n, N);
        for (int i = 0; i < N; i++) bnode_insert(&n, perm[i]);
        int good = 1;
        for (int k = 0; k < N; k++)
            if (bnode_find(&n, k) != k) good = 0;
        check(good && n.n == N, "4096 键随机顺序插入后全可查");
        bnode_free(&n);
        free(perm);
    }

    /* 连续增长档：同一个百万容量节点从 1 个键长到 1000000 个，
     * 题面“键从一到一百万每一档”在这里逐档（每个 N）核对计数、
     * 容量上界与新键可查；每十万档与终点做全量查找核对。 */
    {
        enum { MAXK = 1000000 };
        bnode_t n;
        check(bnode_init(&n, MAXK) == 0, "百万容量节点初始化");
        int step_ok = 1;
        for (int k = 0; k < MAXK; k++) {
            if (bnode_insert(&n, k) != 1) { step_ok = 0; break; }
            if (n.n != k + 1 || bnode_count(&n) != k + 1 || n.n > n.cap) {
                step_ok = 0; break;
            }
            if (bnode_find(&n, k) != k) { step_ok = 0; break; }
            if ((k + 1) % 100000 == 0) {
                for (int j = 0; j <= k; j++) {
                    if (bnode_find(&n, j) != j) { step_ok = 0; break; }
                }
                if (!step_ok) break;
            }
        }
        check(step_ok, "1..1000000 每一档计数/容量/新键可查成立，十万档全量核对通过");
        check(bnode_count(&n) == MAXK, "百万键终点计数=1000000");
        int final_all = 1;
        for (int j = 0; j < MAXK; j++)
            if (bnode_find(&n, j) != j) { final_all = 0; break; }
        check(final_all, "一百万键终点逐个可查且有序就位");
        check(bnode_insert(&n, MAXK) == 0 && n.n == MAXK,
              "百万容量压满后第 1000001 个新键被拒、计数不变");
        bnode_free(&n);
    }
}

/* ------------------------------------------------------------------ */
/* G8：计数账实相符、clear 复用、空指针防御                            */
/* ------------------------------------------------------------------ */

static void gate_count_accounting(void) {
    printf("G8 压满前后计数与实际相符；clear 复用；NULL 防御\n");
    bnode_t n;
    bnode_init(&n, 7);
    for (int i = 0; i < 7; i++) {
        bnode_insert(&n, i * 3 + 1);
        check(bnode_count(&n) == i + 1, "每次插入后 count 与实际键数一致");
    }
    check(bnode_count(&n) == 7, "压满瞬间报 7");
    check(bnode_insert(&n, 999) == 0, "第 8 个被拒");
    check(bnode_count(&n) == 7, "压满后拒绝不改变计数");

    bnode_clear(&n);
    check(bnode_count(&n) == 0 && n.cap == 7, "clear 后计数 0、容量保留");
    for (int i = 0; i < 7; i++)
        check(bnode_insert(&n, 100 + i) == 1 && bnode_count(&n) == i + 1,
              "clear 后缓冲可复用且计数重新累计");
    check(bnode_find(&n, 100) == 0 && bnode_find(&n, 106) == 6,
          "复用后新集合可查");
    bnode_free(&n);

    check(bnode_count(NULL) == 0, "bnode_count(NULL)=0");
    check(bnode_cap(NULL) == 0, "bnode_cap(NULL)=0");
    check(bnode_find(NULL, 1) == -1, "bnode_find(NULL)=-1");
    check(bnode_contains(NULL, 1) == 0, "bnode_contains(NULL)=0");
    check(bnode_insert(NULL, 1) == 0, "bnode_insert(NULL)=0 失败");
    bnode_free(NULL); /* 不应崩溃 */
    check(bnode_init(NULL, 4) == -1, "bnode_init(NULL)=-1");
    {
        bnode_t bad;
        check(bnode_init(&bad, 0) == -1, "cap=0 初始化失败");
        check(bnode_init(&bad, -3) == -1, "负容量初始化失败");
        bnode_free(&bad); /* 失败后字段已复位，free 安全 */
    }
}

/* ------------------------------------------------------------------ */
/* G9：随机操作压测（重复 / 满员 / 查找混合，带参考位图）              */
/* ------------------------------------------------------------------ */

static void gate_stress(void) {
    printf("G9 随机压测 2000 轮、每轮 200 次混合操作\n");
    uint32_t seed = 0x5EED1234u;
    enum { CYCLES = 2000, OPS = 200, KEY_SPACE = 256 };
    for (int cyc = 0; cyc < CYCLES; cyc++) {
        int cap = BK + (int)(xr32(&seed) % 61u); /* 4..64 */
        bnode_t n;
        bnode_init(&n, cap);
        unsigned char seen[KEY_SPACE];
        memset(seen, 0, sizeof(seen));
        int nref = 0;

        for (int op = 0; op < OPS; op++) {
            int key = (int)(xr32(&seed) % KEY_SPACE);
            int existed = seen[key];
            int rc = bnode_insert(&n, key);

            if (existed) {
                check(rc == 1 && n.n == nref, "压测：重复键幂等且计数不变");
            } else if (nref >= cap) {
                check(rc == 0 && n.n == nref, "压测：满员新键被拒且计数不变");
            } else {
                check(rc == 1 && n.n == nref + 1, "压测：新键插入计数加一");
                seen[key] = 1;
                nref++;
            }
            check(bnode_count(&n) == nref, "压测：count 始终等于参考计数");

            if ((op & 31) == 31) {
                int sorted = 1;
                for (int i = 1; i < n.n; i++)
                    if (n.key[i - 1] >= n.key[i]) sorted = 0;
                check(sorted, "压测：节点始终升序");
                int seen_ok = 1;
                for (int k = 0; k < KEY_SPACE; k++)
                    if (seen[k] && bnode_find(&n, k) < 0) seen_ok = 0;
                check(seen_ok, "压测：所有已插入键都可查");
            }
        }

        check(n.n == nref && n.n <= cap, "压测轮末计数/容量不变量");
        int sorted = 1;
        for (int i = 1; i < n.n; i++)
            if (n.key[i - 1] >= n.key[i]) sorted = 0;
        check(sorted, "压测轮末严格升序");
        for (int k = 0; k < KEY_SPACE; k++) {
            int idx = bnode_find(&n, k);
            if (seen[k]) check(idx >= 0 && n.key[idx] == k, "压测轮末已见键可查");
            else check(idx == -1, "压测轮末未见键查不到");
        }
        bnode_free(&n);
    }
}

/* ------------------------------------------------------------------ */
/* G4：50ns 计时门                                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    double med;
    double p90;
    double p99;
    double mn;
    double mx;
} perfstat_t;

static perfstat_t stat_from_samples(double *a, int n) {
    qsort(a, (size_t)n, sizeof(double), cmp_double);
    perfstat_t s;
    s.mn = a[0];
    s.mx = a[n - 1];
    s.med = a[n / 2];
    s.p90 = a[(int)((size_t)n * 90 / 100)];
    s.p99 = a[(int)((size_t)n * 99 / 100)];
    return s;
}

/* 批计时：每轮新建节点（malloc 在计时区外），插入 m 个预生成键，
 * 取“每键平均耗时”的多轮分布，中位数抗同机并行抖动。
 * 这就是紧凑调用循环里单次 bnode_insert 的真实成本口径
 * （与仓库同类验收的计时门一致：外层两次读钟，开销摊到 m 次调用）。 */
static perfstat_t bench_batch(int cap, const int *keys, int m, int rounds) {
    double *av = (double *)malloc((size_t)rounds * sizeof(double));
    for (int r = 0; r < rounds; r++) {
        bnode_t n;
        bnode_init(&n, cap);
        double t0 = now_ns();
        for (int i = 0; i < m; i++)
            bnode_insert(&n, keys[i]);
        double t1 = now_ns();
        av[r] = (t1 - t0) / (double)m;
        bnode_free(&n);
    }
    perfstat_t s = stat_from_samples(av, rounds);
    free(av);
    return s;
}

static void print_perf(const char *name, const perfstat_t *s, int strict) {
    int pass = s->med <= 50.0;
    if (strict && !pass) g_failures++;
    g_checks++;
    printf("G4 PERF %-30s median=%6.2fns p90=%6.2f p99=%7.2f min=%6.2f max=%8.2f "
           "gate(median<=50ns)=%s%s\n",
           name, s->med, s->p90, s->p99, s->mn, s->mx,
           pass ? "PASS" : "MISS", strict ? "" : " [soft: 非-O2/消毒构建仅记录]");
}

static void gate_perf(void) {
    int strict = perf_is_strict();
    printf("G4 单次插入 <= 50ns（严格判定=%s；口径：多轮批计时的每键中位耗时）\n",
           strict ? "是" : "否");

    /*  criterion-5  workload：cap=1024，1000 个 0..999 的随机排列。 */
    int perm[1000];
    uint32_t seed = 0x1234ABCDu;
    for (int i = 0; i < 1000; i++) perm[i] = i;
    for (int i = 999; i > 0; i--) {
        int j = (int)(xr32(&seed) % (uint32_t)(i + 1));
        int t = perm[i]; perm[i] = perm[j]; perm[j] = t;
    }

    perfstat_t s1 = bench_batch(1024, perm, 1000, 121);
    print_perf("batch cap1024/1000随机", &s1, strict);

    /* 挪位最重的路径：降序插入，每次都要右移全部已有键。 */
    int desc[512];
    for (int i = 0; i < 512; i++) desc[i] = 1023 - i;
    perfstat_t sd = bench_batch(1024, desc, 512, 121);
    print_perf("batch cap1024/512降序满挪", &sd, strict);

    perfstat_t s0 = bench_batch(BK, perm, BK, 201);
    print_perf("batch cap4/4", &s0, strict);

    int pool[1024];
    for (int i = 0; i < 1024; i++) pool[i] = i;
    for (int i = 1023; i > 0; i--) {
        int j = (int)(xr32(&seed) % (uint32_t)(i + 1));
        int t = pool[i]; pool[i] = pool[j]; pool[j] = t;
    }
    int caps[] = {16, 64, 256};
    for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); i++) {
        int c = caps[i];
        char name[64];
        snprintf(name, sizeof(name), "batch cap%d/%d随机", c, c);
        perfstat_t s = bench_batch(c, pool, c, 121);
        print_perf(name, &s, strict);
    }

    /* 容量逐档计时：4..1024 每一档都跑降序满挪插入（最重路径），
     * 每档 7 轮取每键中位耗时，逐档核对 50ns——直接对应题目
     * “容量从四改到一千零二十四每一档都满足前四条”里的计时条。 */
    {
        enum { SWEEP_ROUNDS = 7 };
        double *av = (double *)malloc((size_t)SWEEP_ROUNDS * sizeof(double));
        int over = 0, shown = 0;
        double worst = 0.0;
        int worstc = 0;
        for (int c = BK; c <= 1024; c++) {
            for (int r = 0; r < SWEEP_ROUNDS; r++) {
                bnode_t n;
                bnode_init(&n, c);
                double t0 = now_ns();
                for (int k = c - 1; k >= 0; k--)
                    bnode_insert(&n, k);
                double t1 = now_ns();
                av[r] = (t1 - t0) / (double)c;
                bnode_free(&n);
            }
            qsort(av, (size_t)SWEEP_ROUNDS, sizeof(double), cmp_double);
            double med = av[SWEEP_ROUNDS / 2];
            if (med > worst) { worst = med; worstc = c; }
            if (med > 50.0) {
                over++;
                if (strict && shown < 20) {
                    printf("    G4 CAPSWEEP cap=%d median=%.2fns 超过 50ns\n", c, med);
                    shown++;
                }
            }
        }
        free(av);
        g_checks++;
        int sweep_ok = (over == 0);
        if (strict && !sweep_ok) g_failures++;
        printf("G4 PERF-CAPSWEEP caps=%d rounds=%d worst_median=%6.2fns@cap=%d "
               "over50=%d gate=%s%s\n",
               1024 - BK + 1, SWEEP_ROUNDS, worst, worstc, over,
               sweep_ok ? "PASS" : (strict ? "MISS" : "INFO"),
               strict ? "" : " [soft: 非-O2/消毒构建仅记录]");
    }
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "perf") == 0) {
        g_perf_force_strict = 1;
        gate_perf();
        printf("checks=%d failures=%d\n", g_checks, g_failures);
        printf("verdict=%s\n", g_failures == 0 ? "PASS" : "FAIL");
        return g_failures == 0 ? 0 : 1;
    }

    gate_incident();
    gate_thousand();
    gate_capacity_sweep();
    gate_scale();
    gate_count_accounting();
    gate_stress();
    gate_perf();

    printf("checks=%d failures=%d\n", g_checks, g_failures);
    printf("verdict=%s\n", g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
