#include <stddef.h>
/* 重试：最多 n 次，返回成功前的尝试次数。 */
typedef int (*op_fn)(int attempt, void *ctx);
int retry_do(op_fn fn, void *ctx, int max_tries);
