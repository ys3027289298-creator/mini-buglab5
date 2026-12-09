#include <stdio.h>
#include "ringlog.h"
int main(void) {
    rlog_t l;
    rlog_init(&l);
    for (int i = 0; i < 40; i++) rlog_write(&l, i);
    int v, got = 0, bad = 0, expect = 0;
    while (rlog_read(&l, &v)) { got++; if (v != expect + 24) bad++; expect = v - 24; }
    printf("ringlog: wrote 40 into 16, lost=%u read=%d bad=%d\n", rlog_lost(&l), got, bad);
    return 0;
}
