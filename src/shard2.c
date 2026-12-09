#include "shard2.h"

#include <string.h>

/*
 * 分片路由实现。契约见 include/shard2.h 顶部的分层说明。
 *
 * 旧实现只有一行：
 *     return (int)(key % (unsigned)n);
 * 缺陷有三处，且都没有任何校验：
 *   1. n == 0 时 (unsigned)n == 0，整数取模触发 SIGFPE（退出码 136，
 *      即题述“浮点异常”）；
 *   2. n 为负时 (unsigned)n 是接近 UINT_MAX 的巨大除数，key 通常小于
 *      它，取模结果等于 key 本身，再把 > INT_MAX 的无符号结果转成 int
 *      （实现定义），可能得到负分片号；
 *   3. 配置层只确认“是整数”，n == 1 这种退化配置可以直接落分片表并
 *      被读写路径使用；路由入口自身也没有边界复核，单点故障直接打穿
 *      整条链路且无告警。
 * 修复后数学原语对 n >= 1 完备、对 n <= 0 安全拒算；配置准入与服务
 * 路由入口各有一道独立校验（纵深防御）。
 */

int shard_of(unsigned key, int n) {
    if (n == 1) {
        /* 单片：唯一分片 0。显式短路，不依赖 % 1 的代数性质，
         * 也让任何把除数派生为 n-1 之类的外围路径无法在 n=1 除零。 */
        return 0;
    }
    if (n <= 0) {
        /* 非法分片数：绝不做除法，返回越界哨兵，由调用方拦截。 */
        return -1;
    }
    /* n >= 2：(unsigned)n 与 key 均为非负，余数必在 [0,n-1]，
     * 转 int 也不会溢出（n <= INT_MAX 且余数 < n）。 */
    return (int)(key % (unsigned)n);
}

int shard_ok(unsigned key, int n) {
    if (n <= 0) {
        return 0;
    }
    int s = shard_of(key, n);
    return s >= 0 && s < n;
}

int shard_route_checked(unsigned key, int n, int *out) {
    if (out == NULL || n <= 0) {
        return SHARD_ROUTE_E_PARAM;
    }
    /* n == 1 时 shard_of 显式返回 0；n >= 2 返回取模结果。 */
    *out = shard_of(key, n);
    return SHARD_ROUTE_OK;
}

int shard_config_validate(int n) {
    if (n < SHARD_CFG_MIN_COUNT) {
        /* 能走到这里只有 n == 1 或 n <= 0 两种。 */
        if (n == 1) {
            return SHARD_CFG_E_SINGLE;
        }
        return SHARD_CFG_E_NONPOSITIVE;
    }
    if (n > SHARD_CFG_MAX_COUNT) {
        return SHARD_CFG_E_TOO_LARGE;
    }
    return SHARD_CFG_OK;
}

int shard_config_check(const shard_config_t *cfg) {
    if (cfg == NULL) {
        return SHARD_CFG_E_NULL;
    }
    return shard_config_validate(cfg->shard_count);
}

const char *shard_config_strerror(int rc) {
    switch (rc) {
        case SHARD_CFG_OK:
            return "shard config ok";
        case SHARD_CFG_E_NULL:
            return "shard config is null";
        case SHARD_CFG_E_NONPOSITIVE:
            return "shard_count must be positive (n<=0 makes the router "
                   "divide by zero / produce a negative index)";
        case SHARD_CFG_E_SINGLE:
            return "shard_count=1 is a degenerate single-shard configuration "
                   "and is rejected by policy (minimum is "
                   "SHARD_CFG_MIN_COUNT=2); keep the previous shard count";
        case SHARD_CFG_E_TOO_LARGE:
            return "shard_count exceeds supported maximum SHARD_CFG_MAX_COUNT";
        default:
            return "unknown shard config error";
    }
}

void shard_router_init(shard_router_t *r, int initial_count) {
    if (r == NULL) {
        return;
    }
    memset(r, 0, sizeof(*r));
    pthread_mutex_init(&r->lock, NULL);
    r->lock_inited = 1;
    r->count = initial_count;
    /* 初始代次记为 1；每次成功重配递增，便于调用方确认新配置生效。 */
    r->generation = 1;
}

int shard_router_destroy(shard_router_t *r) {
    if (r == NULL || !r->lock_inited) {
        return SHARD_ROUTER_E_PARAM;
    }
    pthread_mutex_destroy(&r->lock);
    r->lock_inited = 0;
    return SHARD_ROUTER_OK;
}

int shard_router_reconfigure(shard_router_t *r, int new_count) {
    if (r == NULL) {
        return SHARD_ROUTER_E_PARAM;
    }
    /* 配置层校验在前：不合法的新值永远不接触运行态，旧配置继续服务。 */
    int rc = shard_config_validate(new_count);
    if (rc != SHARD_CFG_OK) {
        return rc;
    }
    pthread_mutex_lock(&r->lock);
    r->count = new_count;
    r->generation++;
    pthread_mutex_unlock(&r->lock);
    return SHARD_ROUTER_OK;
}

int shard_router_route_ex(shard_router_t *r, unsigned key, int *out,
                          unsigned long long *gen_used) {
    if (r == NULL || out == NULL) {
        return SHARD_ROUTER_E_PARAM;
    }

    pthread_mutex_lock(&r->lock);

    /* 路由层独立复核当前生效配置：配置层校验可能被直接改表、旧行或
     * 并发绕过，这里是读写路径上的最后一道闸。任何不满足准入策略的
     * count（含事故值 1、0、负数、超上限）都在此被挡住。 */
    int n = r->count;
    int cfg_rc = shard_config_validate(n);
    if (cfg_rc != SHARD_CFG_OK) {
        r->rejected++;
        pthread_mutex_unlock(&r->lock);
        return SHARD_ROUTER_E_BADCFG;
    }

    int s = shard_of(key, n);
    /* 契约级兜底：原语若意外给出越界值，按配置故障拒绝，绝不把越界
     * 分片号交给存储读写路径。 */
    if (s < 0 || s >= n) {
        r->rejected++;
        pthread_mutex_unlock(&r->lock);
        return SHARD_ROUTER_E_BADCFG;
    }

    *out = s;
    r->routed++;
    r->shard_requests[s]++;
    if (gen_used != NULL) {
        *gen_used = r->generation;
    }

    pthread_mutex_unlock(&r->lock);
    return SHARD_ROUTER_OK;
}

int shard_router_route(shard_router_t *r, unsigned key, int *out) {
    return shard_router_route_ex(r, key, out, NULL);
}

unsigned long long shard_router_shard_requests(shard_router_t *r, int shard) {
    if (r == NULL || shard < 0 || shard >= SHARD_ROUTER_MAX_SHARDS) {
        return 0;
    }
    pthread_mutex_lock(&r->lock);
    unsigned long long v = r->shard_requests[shard];
    pthread_mutex_unlock(&r->lock);
    return v;
}

unsigned long long shard_router_total(shard_router_t *r) {
    if (r == NULL) {
        return 0;
    }
    pthread_mutex_lock(&r->lock);
    unsigned long long v = r->routed;
    pthread_mutex_unlock(&r->lock);
    return v;
}

int shard_router_snapshot(shard_router_t *r, unsigned long long *out, int cap) {
    if (r == NULL || out == NULL || cap <= 0) {
        return SHARD_ROUTER_E_PARAM;
    }
    pthread_mutex_lock(&r->lock);
    int n = r->count;
    int copy = n < cap ? n : cap;
    if (copy < 0) {
        copy = 0;
    }
    for (int i = 0; i < copy; i++) {
        out[i] = r->shard_requests[i];
    }
    pthread_mutex_unlock(&r->lock);
    return n;
}
