/*
 * shard2 A/B 探针：只使用仓库最初的公开 API（shard_of / shard_ok），
 * 因此同一份源码可以分别链接修复版 src/shard2.c 与 git 基线缺陷版
 * （verify/buggy_ref/shard2.c + 基线 include/shard2.h）。
 *
 * 用法：
 *   shard_ab_fixed            默认跑 n=1..1024 全档扫描（修复版应 PASS）
 *   shard_ab <binary> demo    打印事故原值与负值行为
 *   shard_ab <binary> crash-zero  以 n=0 调用 shard_of：
 *                               基线版会被 SIGFPE 杀死（shell 状态 136），
 *                               修复版安全返回 -1 并退出 0。
 */
#include <stdio.h>
#include <string.h>
#include "shard2.h"

static int run_sweep(void) {
    long routes = 0;
    long bad = 0;
    for (int n = 1; n <= 1024; n++) {
        for (unsigned j = 0; j < 256; j++) {
            unsigned key = j * 2654435761u + (unsigned)n * 40503u;
            int s = shard_of(key, n);
            routes++;
            if (s < 0 || s >= n || !shard_ok(key, n)) {
                bad++;
                if (bad <= 10) {
                    printf("  [OOB] n=%d key=%u s=%d\n", n, key, s);
                }
            }
        }
    }
    printf("AB sweep: %ld routes over n=1..1024, bad=%ld -> %s\n",
           routes, bad, bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}

int main(int argc, char **argv) {
    const char *mode = (argc > 1) ? argv[1] : "sweep";

    if (strcmp(mode, "crash-zero") == 0) {
        /* 基线代码此行触发 key % 0 -> SIGFPE，进程不会执行到返回。 */
        printf("shard_of(1,0)=%d\n", shard_of(1u, 0));
        return 0;
    }
    if (strcmp(mode, "demo") == 0) {
        printf("demo: shard_of(17,4)=%d shard_of(17,1)=%d shard_of(17,0)="
               "(call separately) shard_of(17,-1)=%d shard_ok(17,-1)=%d\n",
               shard_of(17u, 4), shard_of(17u, 1), shard_of(17u, -1),
               shard_ok(17u, -1));
        return 0;
    }
    return run_sweep();
}
