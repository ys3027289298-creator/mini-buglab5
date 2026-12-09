#ifndef INDEX2_H
#define INDEX2_H

#include <stddef.h>
#include <stdint.h>

/* 键到下标的映射：键是定长八字节，八字节全部参与比较。 */
#define IX 16

/* 兼容旧声明的条目类型；实现已改为可增长的开放寻址哈希表。 */
typedef struct { unsigned char key[8]; int idx; int used; } ixent_t;

/*
 * 槽里直接放完整八字节键和值：一次探测读到就能定论，
 * 跨函数调用或低优化级别下也不用再追指针。
 */
typedef struct {
    uint64_t key;   /* 完整八字节键 */
    int idx;        /* 值 */
    int used;       /* 占用标记 */
} ixslot_t;

typedef struct {
    ixent_t e[IX];     /* 兼容保留，未使用 */
    int n;             /* 已有条目数 */
    ixslot_t *slots;   /* 开放寻址槽，容量二的幂 */
    size_t cap;        /* 槽数 */
    uint64_t magic;    /* 内部标记，用于区分已初始化的表 */
} ixt_t;

void ix_init(ixt_t *t);
int  ix_put(ixt_t *t, const unsigned char *key, int idx);
int  ix_get(const ixt_t *t, const unsigned char *key);

#endif
