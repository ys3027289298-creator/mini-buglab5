#!/usr/bin/env bash
#
# run_acceptance.sh —— checksum2 对账校验和五道门验收，产出相互独立的实测记录：
#   record_1_gate_asan.txt   门1-5 全量套件（-O1 -g + ASan+UBSan，含 50ns 计时门）
#   record_2_perf_o2.txt     门4 计时扫秒（-O2，16B 契约负载 best/median，预算 50ns）
#   record_3_gate_o2.txt     门1-5 全量套件（-O2）
#   record_4_make_modes.txt  仓库 Makefile 自带 asan(-O0+san) / plain(-O0) 两种模式
# 任一门判负只看自己那份记录，不互相补偿；脚本最终以总判定退出。
#
# 五条目标（全部同时成立才算过）：
#   1) 同一段字节，分段算与整段算相等；
#   2) 长度 1..1024 全区间逐一相等；
#   3) 分成两段、三段、四段（含不均分切点）都相等；
#   4) 单次校验耗时 <= 50ns（以仓库 demo 的 16 字节块为基准负载）；
#   5) 同一段字节连算 100 次结果完全相同。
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

# 跑一个验收二进制并生成记录：$1=记录名 $2=二进制 $3=参数 $4=门标题
run_gate_record() {
    local rec="$1" bin="$2" args="$3" title="$4"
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
    if [ "$rc" -eq 0 ] && grep -q 'verdict=PASS' "$raw" && ! grep -qE "$SAN_PAT" "$raw"; then
        verdict="PASS"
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
    "$ROOT/tests/test_checksum2.c" "$ROOT/src/checksum2.c" \
    -o "$BUILD/checksum2_gate_o2"
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I"$ROOT/include" \
    "$ROOT/tests/test_checksum2.c" "$ROOT/src/checksum2.c" \
    -o "$BUILD/checksum2_gate_asan"
set +e
echo "build ok"

# ---------- 记录 1：ASan+UBSan 全量五门 ----------
run_gate_record record_1_gate_asan.txt \
    "$BUILD/checksum2_gate_asan" "all" \
    "门1-5 全量套件（ASan+UBSan，计时门多批最优）"

# ---------- 记录 2：-O2 计时扫秒（门4） ----------
run_gate_record record_2_perf_o2.txt \
    "$BUILD/checksum2_gate_o2" "perf" \
    "门4 单次校验 <= 50ns（-O2，16B 契约负载 + 长度扫秒）"

# ---------- 记录 3：-O2 全量五门 ----------
run_gate_record record_3_gate_o2.txt \
    "$BUILD/checksum2_gate_o2" "all" \
    "门1-5 全量套件（-O2）"

# ---------- 记录 4：仓库 Makefile 自带两种模式 ----------
REC="$OUT/record_4_make_modes.txt"
RAW="$OUT/.record_4_make_modes.raw"
TMP="$OUT/record_4_make_modes.tmp"
env_header > "$TMP"
echo "## 仓库 Makefile 回归：MODE=asan（默认，-g + ASan/UBSan）与 MODE=plain（-O0 -g）" >> "$TMP"
echo "# command: make MODE=asan build/asan/test_checksum2 && ./build/asan/test_checksum2 ; make MODE=plain build/plain/test_checksum2 && ./build/plain/test_checksum2" >> "$TMP"
echo >> "$TMP"
{
    echo "### make MODE=asan"
    make -C "$ROOT" CC="$CC" MODE=asan build/asan/test_checksum2
    echo "--- run build/asan/test_checksum2 ---"
    "$ROOT/build/asan/test_checksum2"
    echo "asan_run_exit=$?"
    echo
    echo "### make MODE=plain"
    make -C "$ROOT" CC="$CC" MODE=plain build/plain/test_checksum2
    echo "--- run build/plain/test_checksum2 ---"
    "$ROOT/build/plain/test_checksum2"
    echo "plain_run_exit=$?"
} > "$RAW" 2>&1
rc=$?
cat "$RAW" >> "$TMP"
echo >> "$TMP"
make_verdict="FAIL"
if [ "$rc" -eq 0 ] \
   && grep -q 'asan_run_exit=0' "$RAW" \
   && grep -q 'plain_run_exit=0' "$RAW" \
   && grep -c 'verdict=PASS' "$RAW" | grep -q '^2$' \
   && ! grep -qE "$SAN_PAT" "$RAW"; then
    make_verdict="PASS"
fi
echo "wrapper_exit=$rc" >> "$TMP"
echo "VERDICT: $make_verdict" >> "$TMP"
mv "$TMP" "$REC"
rm -f "$RAW"
cat "$REC"

# ---------- 总判定：四份记录全部 PASS ----------
echo
echo "== 验收记录汇总 =="
overall="PASS"
for rec in "$OUT"/record_*.txt; do
    v="$(grep '^VERDICT:' "$rec" | tail -1 | awk '{print $2}')"
    echo "  $(basename "$rec"): ${v:-MISSING}"
    [ "$v" = "PASS" ] || overall="FAIL"
done
if [ "$overall" = "PASS" ]; then
    echo "ACCEPTANCE: PASS —— 五条目标同时成立"
else
    echo "ACCEPTANCE: FAIL —— 存在未通过的门，见 $OUT"
    exit 1
fi
