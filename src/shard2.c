#include "shard2.h"
int shard_of(unsigned key, int n) {
    /* n 为一时除零；n 为负时结果是负数 */
    return (int)(key % (unsigned)n);
}
int shard_ok(unsigned key, int n) {
    int s = shard_of(key, n);
    return s >= 0 && s < n;
}
