#include <stdio.h>
#include "shard2.h"
int main(void) {
    setbuf(stdout, NULL);
    printf("shard2: key=17 n=4 -> %d\n", shard_of(17, 4));
    printf("shard2: key=17 n=1 -> %d\n", shard_of(17, 1));
    return 0;
}
