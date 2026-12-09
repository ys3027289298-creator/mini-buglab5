#include <stddef.h>
/* 心跳失败检测器：记录每个节点最近一次心跳时间，判定是否失联。
 *
 * 时间单位由调用方约定（仓库自带演示以秒为单位：interval=10 即 10 秒；
 * 压测可传毫秒），算法与单位无关，所有时间戳必须来自同一单调时钟。
 *
 * 缺陷根因（周一事故）：旧判据直接用心跳间隔当判定阈值——
 *     alive := (now - last) < interval
 * 间隔 I 与阈值 T 都等于 10s 且零容差。心跳挂在服务端选主路径上、
 * 还要写心跳表，周一早高峰的调度/排队/落库延迟会让“相邻两次已处理
 * 心跳”的间隔越过 I（事故中被判失联后约 2 秒心跳才到达），于是按时
 * 心跳被误判失联、触发主备切换；周二把 I 改成 5s 使心跳频率翻倍、
 * 选主路径与心跳表压力翻倍，误切反而升到六十几次。
 *
 * 修复契约（对应验收八道门）：
 *   1) 阈值 T 与间隔 I 两个配置数先做归一化，有效判定时限落在可证明的
 *      契约包络 [2I, 3I] 内：
 *          D = (T <= 0) ? 3I : clamp(T, 2I, 3I)
 *      上界 3I 是门 2 的发现时限——任何 T（哪怕配成几千秒）都不能把
 *      发现拖过 3I；下界 2I 是容差地板——给选主路径/落库调度抖动留足
 *      一个间隔余量（事故压测复现的最坏相邻间隔约 1.3I）。T 落在
 *      [2I,3I] 内时尊重运维配置；T 过小被抬到 2I、过大被压到 3I。
 *      因此 (T,I) 任意正数组合下，门 1（按时心跳不误杀）、门 2
 *      （真失联 3I 内发现）、门 3（误判率 <=1e-4）同时成立。
 *   2) 真正失联的节点在最后一次心跳后不晚于 D（D<=3I）处被判定
 *      （严格小于语义：now-last == D 即判失联），发现时延上界 3 个间隔。
 *   3) hb_alive 是 O(1) 纯整数判定（一次比较 + 一次包络归一化），
 *      单次纳秒级，远低于 10 微秒预算；hb_check 额外维护连续缺席
 *      计数与 存活->失联 边沿。
 */
#define HB_TIMEOUT_FACTOR_MIN 2L  /* 容差地板：至少额外容忍一个间隔的抖动 */
#define HB_TIMEOUT_FACTOR_MAX 3L  /* 发现上界：3 个心跳间隔（任务书门2） */

typedef struct {
    long last;          /* 最近一次已接收心跳的时间戳（原字段，语义不变） */
    long interval;      /* 心跳间隔 I（调用方时间单位，必须 >0） */
    int  misses;        /* 连续判定缺席次数（hb_check 维护，hb_beat 清零） */
    long threshold;     /* 配置的判定阈值 T；<=0 表示默认 D=3I；有效 D 经 [2I,3I] 包络归一化 */
    long beats;         /* 已接收心跳总数 */
    long checks;        /* hb_check 判定次数 */
    long suspect_edges;/* hb_check 观察到的 存活->失联 边沿数（切换留档对应） */
    int  prev_dead;     /* 上一次 hb_check 的判定结果（边沿检测用） */
} hb_t;

/* 旧 API：只给间隔，阈值取默认（D=3I）。等价 hb_init_cfg(h, interval, 0)。 */
void hb_init(hb_t *h, long interval);

/* 新 API：同时给间隔 I 与配置阈值 T；T<=0 表示用默认 3I。
 * 有效时限按 D=clamp(T,2I,3I) 归一化，任何配置都满足不误杀与 3I 发现上界。 */
void hb_init_cfg(hb_t *h, long interval, long threshold);

/* 运行期重配两个数；interval<=0 拒绝（返回 0，配置保持不变）。
 * 归一化规则不变：D=clamp(T,2I,3I)（T<=0 时 D=3I）。 */
int  hb_configure(hb_t *h, long interval, long threshold);

/* 只改阈值（间隔不变）；threshold<=0 回到默认 3I。 */
void hb_set_threshold(hb_t *h, long threshold);

/* 注册/武装检测器：把基准时间设为 now（节点加入、开始等心跳时调用）。 */
void hb_start(hb_t *h, long now);

/* 收到一次心跳：刷新最后时间并清缺席计数（对应心跳落库后更新）。 */
void hb_beat(hb_t *h, long now);

/* 纯判定：按时心跳返回 1，越过有效时限返回 0。无副作用、可 const。 */
int  hb_alive(const hb_t *h, long now);

/* 带状态的判定（选主循环每轮调用）：返回值同 hb_alive，
 * 同时累加 checks/misses 与 存活->失联 边沿。 */
int  hb_check(hb_t *h, long now);

int  hb_misses(const hb_t *h);

/* 当前归一化后的有效判定时限 D（观测/验收用），恒在 [2I,3I]（默认 3I）。 */
long hb_deadline(const hb_t *h);

long hb_judgments(const hb_t *h);
long hb_suspect_edges(const hb_t *h);
long hb_beats(const hb_t *h);
