#include <stddef.h>
/* 熔断器：连续失败到阈值就打开。 */
typedef struct { int fails; int threshold; int open; } cb_t;
void cb_init(cb_t *c, int threshold);
int  cb_allow(cb_t *c);
void cb_result(cb_t *c, int ok);
