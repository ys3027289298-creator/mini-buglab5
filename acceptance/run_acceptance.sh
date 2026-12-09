#!/usr/bin/env bash
#
# run_acceptance.sh —— btree2 有序节点八道门验收。
#
# 产出相互独立的实测记录到 artifacts/acceptance/：
#   record_1_gate_asan.txt        全量门套件（-O1 -g + ASan+UBSan，计时软判定）
#   record_2_perf_o2.txt          G4 计时门（-O2，50ns 权威严格判定，含 perf 子命令）
#   record_3_gate_o2.txt          全量门套件（-O2，计时严格判定）
#   record_4_make_modes.txt       仓库 Makefile 的 asan(-O0+san) / plain(-O0) 两种模式 + make run 全量回归
#   record_5_baseline_rejected.txt 负面对照：缺陷版节点必须被同一组事故断言判负，
#                                 且 ASan 下无越界报告（题面“越界报错一次都没有”）
#
# 任一门判负只看自己那份记录，不互相补偿；脚本最后以 ACCEPTANCE: PASS/FAIL 总判定退出。
#
# 用法: bash acceptance/run_acceptance.sh
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/artifacts/acceptance"
BUILD="$ROOT/build/accept"
CC="${CC:-gcc}"
SAN_PAT='ERROR: AddressSanitizer|runtime error:|UndefinedBehaviorSanitizer|ThreadSanitizer|LeakSanitizer|heap-buffer-overflow|stack-buffer-overflow|use-after-free|SUMMARY: '

mkdir -p "$OUT" "$BUILD"

env_header() {
    echo "# generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# host: $(uname -srm)"
    echo "# compiler: $($CC --version | head -1)"
    echo "# cpu: $(grep -m1 'Model name' /proc/cpuinfo | cut -d: -f2 | sed 's/^ //')"
    echo "# loadavg: $(cut -d' ' -f1-3 /proc/loadavg)"
    echo
}

# 运行一个验收二进制并落记录。
# 参数: $1=记录名 $2=二进制 $3=参数(可空) $4=标题 $5=期望极性 gate|baseline
#   gate     : 要求 rc=0 且输出含 verdict=PASS 且无消毒报错
#   baseline : 要求 rc!=0 且输出含 verdict=FAIL 且无消毒报错（负面对照生效）
run_record() {
    local rec="$1" bin="$2" args="$3" title="$4" polarity="$5"
    local raw="$OUT/.${rec}.raw" tmp="$OUT/${rec}.tmp" rc=0 verdict="FAIL"
    env_header > "$tmp"
    echo "## $title" >> "$tmp"
    echo "# command: $bin $args" >> "$tmp"
    echo >> "$tmp"
    # shellcheck disable=SC2086
    "$bin" $args > "$raw" 2>&1
    rc=$?
    cat "$raw" >> "$tmp"
    echo >> "$tmp"
    echo "exit_code=$rc" >> "$tmp"
    local san_hit=0
    grep -qE "$SAN_PAT" "$raw" && san_hit=1
    if [ "$polarity" = "gate" ]; then
        if [ "$rc" -eq 0 ] && grep -q 'verdict=PASS' "$raw" && [ "$san_hit" -eq 0 ]; then
            verdict="PASS"
        fi
    else
        if [ "$rc" -ne 0 ] && grep -q 'verdict=FAIL' "$raw" && [ "$san_hit" -eq 0 ]; then
            verdict="PASS"
        fi
    fi
    echo "sanitizer_report=$san_hit" >> "$tmp"
    echo "VERDICT: $verdict" >> "$tmp"
    mv "$tmp" "$OUT/$rec"
    rm -f "$raw"
    cat "$OUT/$rec"
    echo
    return 0
}

echo "== 构建验收二进制 =="
set -e
COMMON="-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -I$ROOT/include"

$CC $COMMON -O2 \
    "$ROOT/tests/test_btree2.c" "$ROOT/src/btree2.c" \
    -o "$BUILD/btree_gate_o2"
$CC $COMMON -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$ROOT/tests/test_btree2.c" "$ROOT/src/btree2.c" \
    -o "$BUILD/btree_gate_asan"
$CC $COMMON -O2 \
    "$ROOT/acceptance/baseline_incident.c" \
    -o "$BUILD/btree_baseline_o2"
$CC $COMMON -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    "$ROOT/acceptance/baseline_incident.c" \
    -o "$BUILD/btree_baseline_asan"
echo "build ok"
set +e

FAIL_COUNT=0

run_record record_1_gate_asan.txt \
    "$BUILD/btree_gate_asan" "" \
    "G1-G9 全量门套件（ASan+UBSan，-O1；G4 计时软判定）" gate \
    || true
grep -q '^VERDICT: PASS$' "$OUT/record_1_gate_asan.txt" || FAIL_COUNT=$((FAIL_COUNT+1))

run_record record_2_perf_o2.txt \
    "$BUILD/btree_gate_o2" "perf" \
    "G4 计时门（-O2，50ns 中位数权威严格判定）" gate \
    || true
grep -q '^VERDICT: PASS$' "$OUT/record_2_perf_o2.txt" || FAIL_COUNT=$((FAIL_COUNT+1))

run_record record_3_gate_o2.txt \
    "$BUILD/btree_gate_o2" "" \
    "G1-G9 全量门套件（-O2；G4 严格判定）" gate \
    || true
grep -q '^VERDICT: PASS$' "$OUT/record_3_gate_o2.txt" || FAIL_COUNT=$((FAIL_COUNT+1))

# ---------- 记录 4：仓库 Makefile 两种模式 + make run 全量回归 ----------
REC="$OUT/record_4_make_modes.txt"
TMP="$REC.tmp"
env_header > "$TMP"
{
    echo "## 仓库 Makefile 回归：MODE=asan（默认，-O0 -g + ASan/UBSan）与 MODE=plain（-O0 -g）"
    echo
    echo "### make MODE=asan build/asan/test_btree2"
    make -C "$ROOT" CC="$CC" MODE=asan build/asan/test_btree2
    echo "--- run build/asan/test_btree2 ---"
    "$ROOT/build/asan/test_btree2" > "$OUT/.m4_asan.raw" 2>&1
    echo "asan_bin_exit=$?"
    tail -n 12 "$OUT/.m4_asan.raw"
    echo
    echo "### make MODE=plain build/plain/test_btree2"
    make -C "$ROOT" CC="$CC" MODE=plain build/plain/test_btree2
    echo "--- run build/plain/test_btree2 ---"
    "$ROOT/build/plain/test_btree2" > "$OUT/.m4_plain.raw" 2>&1
    echo "plain_bin_exit=$?"
    tail -n 12 "$OUT/.m4_plain.raw"
    echo
    echo "### make run（全部 20 个组件测试，默认 asan 模式）"
    make -C "$ROOT" CC="$CC" run > "$OUT/.m4_run.raw" 2>&1
    echo "make_run_exit=$?"
    grep -E '^== |^exit=' "$OUT/.m4_run.raw" | tail -n 50
} >> "$TMP" 2>&1
rm -f "$OUT/.m4_asan.raw" "$OUT/.m4_plain.raw" "$OUT/.m4_run.raw"

verdict4="FAIL"
if grep -q 'asan_bin_exit=0' "$TMP" && grep -q 'verdict=PASS' "$TMP" \
   && ! grep -qE "$SAN_PAT" "$TMP"; then
    # plain 段在 -O0 下计时为软判定，同样要求通过
    if grep -q 'plain_bin_exit=0' "$TMP"; then verdict4="PASS"; fi
fi
echo "VERDICT: $verdict4" >> "$TMP"
mv "$TMP" "$REC"
cat "$REC"
echo
[ "$verdict4" = "PASS" ] || FAIL_COUNT=$((FAIL_COUNT+1))

# ---------- 记录 5：负面对照 ----------
run_record record_5_baseline_rejected.txt \
    "$BUILD/btree_baseline_o2" "" \
    "负面对照（-O2）：缺陷版挤掉第一个键，事故断言必须判负" baseline \
    || true
grep -q '^VERDICT: PASS$' "$OUT/record_5_baseline_rejected.txt" || FAIL_COUNT=$((FAIL_COUNT+1))

# 缺陷版在消毒构建下也必须只报逻辑缺陷、不报内存越界。
RAW="$OUT/.record_5_asan.raw"
"$BUILD/btree_baseline_asan" > "$RAW" 2>&1
brc=$?
echo "## 负面对照（ASan+UBSan）：exit=$brc，下面是输出末尾" >> "$OUT/record_5_baseline_rejected.txt"
tail -n 12 "$RAW" >> "$OUT/record_5_baseline_rejected.txt"
if [ "$brc" -ne 0 ] && grep -q 'verdict=FAIL' "$RAW" && ! grep -qE "$SAN_PAT" "$RAW"; then
    echo "baseline_asan_sanitizer_clean=yes" >> "$OUT/record_5_baseline_rejected.txt"
else
    echo "baseline_asan_sanitizer_clean=no" >> "$OUT/record_5_baseline_rejected.txt"
    FAIL_COUNT=$((FAIL_COUNT+1))
fi
rm -f "$RAW"

echo "================================================================"
if [ "$FAIL_COUNT" -eq 0 ]; then
    echo "ACCEPTANCE: PASS（5 份记录全部符合预期）"
    exit 0
else
    echo "ACCEPTANCE: FAIL（$FAIL_COUNT 份记录未通过，见 $OUT/record_*.txt）"
    exit 1
fi
