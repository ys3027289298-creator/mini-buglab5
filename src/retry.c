#include "retry.h"
int retry_do(op_fn fn, void *ctx, int max_tries) {
    int tries = 0;
    /* 循环条件写成 <=，比 max_tries 多试一次 */
    while (tries <= max_tries) {
        if (fn(tries, ctx)) return tries + 1;
        tries++;
    }
    return 0;
}
