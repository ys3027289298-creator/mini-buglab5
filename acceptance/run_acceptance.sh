#!/usr/bin/env bash
#
# run_acceptance.sh —— timeout2 时间预算扣减八道门验收，产出相互独立的实测记录：
#   record_1_gate_asan.txt       门1-8 全量套件（-O1 -g + ASan+UBSan）
#   record_2_perf_o2.txt         门5 单次扣减耗时（-O2，8ns 闸门）
#   record_3_gate_o2.txt         门1-8 全量套件（-O2）
#   record_4_make_modes.txt      仓库 Makefile 自带 asan(-O0+san) / plain(-O0) 两种模式
#   record_5_baseline_rejected.txt 负面对照：修复前实现必须被同一套门判负
# 任一门判负只看自己那份记录，不互相补偿；脚本最终以总判定退出。
#
# 八条目标（全部同时成立才算过）：
#   1) 扣减之后超过预算必须返回失败；
#   2) 预算在任何时刻不变成负数；
#   3) 100ms 预算、三次各 60ms，第三次必须失败；
#   4) 剩余时间在任何时刻可读且不为负；
#   5) 一次扣减耗时不超过 8ns；
#   6) 一笔请求里扣 1000 次之后，预算与剩余时间相符；
#   7) 预算从 1ms 到 60000ms 每一档都满足门 1-6；
#   8) 扣减次数从 1 次到 10000 次每一档都满足门 1-4。
#
# 用法: bash acceptance/run_acceptance.sh
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/artifacts/acceptance"
BUILD="$ROOT/build/accept"
CC="${CC:-gcc}"
SAN_PAT='ERROR: AddressSanitizer|runtime error:|UndefinedBehaviorSanitizer|ThreadSanitizer|LeakSanitizer|heap-buffer-overflow|stack-buffer-overflow|use-after-free'

mkdir -p "$OUT" "$BUILD"

env_header() {
    echo "# generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "# host: $(uname -srm)"
    echo "# compiler: $($CC --version | head -1)"
    echo "# cpu: $(grep -m1 'Model name' /proc/cpuinfo | cut -d: -f2 | sed 's/^ //')"
    echo
}

# 跑一个验收二进制并生成记录：$1=记录名 $2=二进制 $3=参数 $4=门标题 $5=required_exit
# required_exit=0 表示要求通过（rc 0 且 verdict=PASS）；=1 表示负面对照（要求 rc != 0 且 verdict=FAIL）
run_gate_record() {
    local rec="$1" bin="$2" args="$3" title="$4" required_exit="${5:-0}"
    local raw="$OUT/.${rec}.raw" tmp="$OUT/${rec}.tmp" rc=0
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
    local verdict="FAIL"
    if [ "$required_exit" -eq 0 ]; then
        if [ "$rc" -eq 0 ] && grep -q 'verdict=PASS' "$raw" && ! grep -qE "$SAN_PAT" "$raw"; then
            verdict="PASS"
        fi
    else
        # 负面对照：旧实现必须失败，且没有 sanitizer 报错干扰判定
        if [ "$rc" -ne 0 ] && grep -q 'verdict=FAIL' "$raw" && ! grep -qE "$SAN_PAT" "$raw"; then
            verdict="PASS"
        fi
    fi
    echo "VERDICT: $verdict" >> "$tmp"
    mv "$tmp" "$OUT/$rec"
    rm -f "$raw"
    cat "$OUT/$rec"
    return 0
}

echo "== 构建验收二进制 =="
set -e
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -O2 \
    -I"$ROOT/include" \
    "$ROOT/tests/test_timeout2.c" "$ROOT/src/timeout2.c" \
    -o "$BUILD/timeout2_gate_o2"
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$ROOT/include" \
    "$ROOT/tests/test_timeout2.c" "$ROOT/src/timeout2.c" \
    -o "$BUILD/timeout2_gate_asan"
# 负面对照：同一套测试 + 修复前的实现（不链入正式 src）
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -O2 \
    -I"$ROOT/include" \
    "$ROOT/tests/test_timeout2.c" "$ROOT/acceptance/old_timeout2_buggy.c" \
    -o "$BUILD/timeout2_baseline_buggy"
set +e
echo "build ok"

# ---------- 记录 1：ASan+UBSan 全量八门 ----------
run_gate_record record_1_gate_asan.txt \
    "$BUILD/timeout2_gate_asan" "" \
    "门1-8 全量套件（ASan+UBSan，计时门以 -O2 为准）" 0

# ---------- 记录 2：-O2 计时扫秒（门5） ----------
run_gate_record record_2_perf_o2.txt \
    "$BUILD/timeout2_gate_o2" "perf" \
    "门5 单次扣减 <= 8ns（-O2）" 0

# ---------- 记录 3：-O2 全量八门 ----------
run_gate_record record_3_gate_o2.txt \
    "$BUILD/timeout2_gate_o2" "" \
    "门1-8 全量套件（-O2）" 0

# ---------- 记录 4：仓库 Makefile 自带两种模式 ----------
REC="$OUT/record_4_make_modes.txt"
RAW="$OUT/.record_4_make_modes.raw"
TMP="$OUT/record_4_make_modes.tmp"
env_header > "$TMP"
echo "## 仓库 Makefile 回归：MODE=asan（默认，-g + ASan/UBSan）与 MODE=plain（-O0 -g）" >> "$TMP"
echo "# command: make MODE=asan build/asan/test_timeout2 && ./build/asan/test_timeout2 ; make MODE=plain build/plain/test_timeout2 && ./build/plain/test_timeout2" >> "$TMP"
echo >> "$TMP"
{
    echo "### make MODE=asan"
    make -C "$ROOT" CC="$CC" MODE=asan build/asan/test_timeout2
    echo "--- run build/asan/test_timeout2 ---"
    "$ROOT/build/asan/test_timeout2"
    echo "asan_run_exit=$?"
    echo
    echo "### make MODE=plain"
    make -C "$ROOT" CC="$CC" MODE=plain build/plain/test_timeout2
    echo "--- run build/plain/test_timeout2 ---"
    "$ROOT/build/plain/test_timeout2"
    echo "plain_run_exit=$?"
} > "$RAW" 2>&1
rc=$?
cat "$RAW" >> "$TMP"
echo >> "$TMP"
make_verdict="FAIL"
if [ "$rc" -eq 0 ] \
   && grep -q 'asan_run_exit=0' "$RAW" \
   && grep -q 'plain_run_exit=0' "$RAW" \
   && [ "$(grep -c 'verdict=PASS' "$RAW")" -eq 2 ] \
   && ! grep -qE "$SAN_PAT" "$RAW"; then
    make_verdict="PASS"
fi
echo "wrapper_exit=$rc" >> "$TMP"
echo "VERDICT: $make_verdict" >> "$TMP"
mv "$TMP" "$REC"
rm -f "$RAW"
cat "$REC"

# ---------- 记录 5：负面对照，修复前实现必须被拒 ----------
run_gate_record record_5_baseline_rejected.txt \
    "$BUILD/timeout2_baseline_buggy" "" \
    "负面对照：修复前实现跑同一套门必须 FAIL（证明门能抓住原缺陷）" 1

# ---------- 总判定：五份记录全部 PASS ----------
echo
echo "== 验收记录汇总 =="
overall="PASS"
for rec in "$OUT"/record_*.txt; do
    v="$(grep '^VERDICT:' "$rec" | tail -1 | awk '{print $2}')"
    echo "  $(basename "$rec"): ${v:-MISSING}"
    [ "$v" = "PASS" ] || overall="FAIL"
done
if [ "$overall" = "PASS" ]; then
    echo "ACCEPTANCE: PASS —— 八条目标同时成立，且负面对照确认旧实现被拒"
else
    echo "ACCEPTANCE: FAIL —— 存在未通过的门，见 $OUT"
    exit 1
fi
