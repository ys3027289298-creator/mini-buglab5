/*
 * baseline_incident.c —— 负面对照：题述缺陷版“有序节点”的独立复现。
 *
 * 这个文件不链接正式的 src/btree2.c，也不 include btree2.h，
 * 而是把事故里的缺陷实现原样写出来：容量固定 4 的升序数组，
 * 满员后新来的键不返回失败，而是把第一个（最小/最旧）键左移挤掉，
 * 再按有序方式插入；n 始终保持 4，所有访问都在数组内，
 * 所以 ASan/UBSan 不会报越界——与题面“越界的报错一次都没有”一致。
 *
 * 验收脚本要求本程序：
 *   - 检出缺陷并以非 0 退出；
 *   - 输出 verdict=FAIL（说明 G1 那组事故断言确实能抓住这类缺陷，
 *     而不是无论实现对错都通过）。
 */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

enum { BUG_CAP = 4 };

typedef struct {
    int key[BUG_CAP];
    int n;
} bugnode_t;

static void bug_init(bugnode_t *b) {
    b->n = 0;
}

static int bug_find(const bugnode_t *b, int key) {
    int i = 0;
    while (i < b->n && b->key[i] < key) i++;
    if (i < b->n && b->key[i] == key) return i;
    return -1;
}

/* 缺陷实现：满员时挤掉第一个键再插入（而不是返回失败）。 */
static int bug_insert(bugnode_t *b, int key) {
    if (b->n >= BUG_CAP) {
        /* 把 key[1..3] 左移覆盖 key[0]：第一个键就此丢失。 */
        for (int j = 0; j < BUG_CAP - 1; j++)
            b->key[j] = b->key[j + 1];
        b->n = BUG_CAP - 1; /* 挪出一个空位后按 3 个有效键处理 */
    }
    int i = b->n;
    while (i > 0 && b->key[i - 1] > key) {
        b->key[i] = b->key[i - 1];
        i--;
    }
    b->key[i] = key;
    b->n++;
    return 1; /* 缺陷版永远报成功 */
}

typedef struct {
    int row[16];
    int n;
} bugdtable_t;

/* 去重表（数据库节点表）模型：上层只凭内存节点的查找结果决定是否写表，
 * 节点说“没有”就追加一行——表本身不加唯一约束，所以节点丢键时
 * 被重插的键会在表里留下第二条重复行。 */
static void dt_append(bugdtable_t *d, int key) {
    d->row[d->n++] = key;
}

/* 与正式套件相同的上层去重路径：节点命中则不写表；节点未命中则
 * 缺陷版插入“成功”，上层把键追加进数据库节点表。 */
static int upper_ingest(bugnode_t *node, bugdtable_t *dt, int key) {
    if (bug_find(node, key) >= 0) return 0;
    bug_insert(node, key);
    dt_append(dt, key);
    return 1;
}

int main(void) {
    int defects = 0;

    /* 场景一：升序 1..5，第五个插入后第一个必须还在。 */
    bugnode_t n;
    bug_init(&n);
    for (int k = 1; k <= 5; k++) bug_insert(&n, k);
    printf("baseline: after insert 1..5 n=%d keys=", n.n);
    for (int i = 0; i < n.n; i++) printf("%d ", n.key[i]);
    printf("\n");
    if (n.n != 4) { printf("  defect: count=%d (expected 4)\n", n.n); defects++; }
    if (bug_find(&n, 1) < 0) {
        printf("  defect reproduced: first key 1 lost after fifth insert\n");
        defects++;
    } else {
        printf("  unexpected: key 1 still present\n");
    }
    if (bug_find(&n, 5) < 0) {
        printf("  defect: fifth key 5 missing\n");
        defects++;
    }

    /* 场景二：题述去重链路——五键灌入后重插被挤掉的键 1，
     * 去重表必须仍只有 1..4 四行、无重复。 */
    bugnode_t node;
    bugdtable_t dt;
    bug_init(&node);
    dt.n = 0;
    int stream[] = {1, 2, 3, 4, 5, 1};
    for (size_t i = 0; i < sizeof(stream) / sizeof(stream[0]); i++)
        upper_ingest(&node, &dt, stream[i]);
    printf("baseline: dedup table rows=%d:", dt.n);
    for (int i = 0; i < dt.n; i++) printf(" %d", dt.row[i]);
    printf("\n");
    int dup = 0;
    for (int i = 0; i < dt.n; i++)
        for (int j = i + 1; j < dt.n; j++)
            if (dt.row[i] == dt.row[j]) dup = 1;
    if (dup) {
        printf("  defect reproduced: duplicate row for evicted key in dedup table\n");
        defects++;
    }
    if (dt.n != 4) {
        printf("  defect: dedup table has %d rows (expected 4)\n", dt.n);
        defects++;
    }
    if (bug_find(&node, 1) < 0) {
        printf("  defect: node cannot find key 1 (the evicted one)\n");
        defects++;
    }

    /* 场景三：降序序列 10,8,6,4,2 —— 第一个排序键 4 被挤掉。 */
    bugnode_t d;
    bug_init(&d);
    int seq[] = {10, 8, 6, 4, 2};
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++)
        bug_insert(&d, seq[i]);
    printf("baseline: descending seq n=%d keys=", d.n);
    for (int i = 0; i < d.n; i++) printf("%d ", d.key[i]);
    printf("\n");
    if (bug_find(&d, 4) < 0) {
        printf("  defect reproduced: smallest key 4 evicted by fifth insert\n");
        defects++;
    }

    if (defects > 0) {
        printf("baseline_defects=%d (negative control correctly fails the gates)\n",
               defects);
        printf("verdict=FAIL\n");
        return 1;
    }
    printf("baseline unexpectedly passed\nverdict=PASS\n");
    return 0;
}
