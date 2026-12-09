#include <stddef.h>
/* 分片路由：按 key 选分片，分片数可配。 */
int shard_of(unsigned key, int n);
/* 判断路由是否落在合法范围 */
int shard_ok(unsigned key, int n);
