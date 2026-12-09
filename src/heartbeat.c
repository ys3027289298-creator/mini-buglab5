#include "heartbeat.h"

/* 归一化有效判定时限：D = clamp(T, 2I, 3I)，T<=0 时取默认 3I。
 * 3I 是“真失联三倍间隔内发现”的硬上界——任意配置的 T 都不能把
 * 发现拖过 3I；2I 是容忍选主路径/落库抖动的容差地板（事故压测中
 * 最坏相邻间隔约 1.3I）——T 再小也不会把按时心跳判死；T 落在
 * [2I,3I] 内时尊重运维配置。这样 (T,I) 任意正数组合下门1/2/3 同时成立。 */
long hb_deadline(const hb_t *h) {
    long interval = h->interval > 0 ? h->interval : 1;
    long d_min = interval * HB_TIMEOUT_FACTOR_MIN;
    long d_max = interval * HB_TIMEOUT_FACTOR_MAX;
    if (h->threshold <= 0) return d_max;
    if (h->threshold < d_min) return d_min;
    if (h->threshold > d_max) return d_max;
    return h->threshold;
}

void hb_init(hb_t *h, long interval) {
    h->last = 0;
    h->interval = interval;
    h->misses = 0;
    h->threshold = 0;
    h->beats = 0;
    h->checks = 0;
    h->suspect_edges = 0;
    h->prev_dead = 0;
}

void hb_init_cfg(hb_t *h, long interval, long threshold) {
    hb_init(h, interval);
    h->threshold = threshold;
}

int hb_configure(hb_t *h, long interval, long threshold) {
    if (interval <= 0) return 0;
    h->interval = interval;
    h->threshold = threshold;
    return 1;
}

void hb_set_threshold(hb_t *h, long threshold) {
    h->threshold = threshold;
}

void hb_start(hb_t *h, long now) {
    h->last = now;
}

void hb_beat(hb_t *h, long now) {
    h->last = now;
    h->misses = 0;
    h->beats++;
}

int hb_alive(const hb_t *h, long now) {
    /* O(1)：一次减法 + 一次时限比较。保持旧判据的严格小于边界语义：
     * now-last 恰好等于 D 时判失联。负时间差（时钟回拨/乱序）自然
     * 小于正时限，仍判存活，与旧实现行为一致。 */
    return (now - h->last) < hb_deadline(h);
}

int hb_check(hb_t *h, long now) {
    int alive = hb_alive(h, now);
    h->checks++;
    if (alive) {
        h->prev_dead = 0;
    } else {
        h->misses++;
        if (!h->prev_dead) h->suspect_edges++;
        h->prev_dead = 1;
    }
    return alive;
}

int hb_misses(const hb_t *h) {
    return h->misses;
}

long hb_judgments(const hb_t *h) {
    return h->checks;
}

long hb_suspect_edges(const hb_t *h) {
    return h->suspect_edges;
}

long hb_beats(const hb_t *h) {
    return h->beats;
}
