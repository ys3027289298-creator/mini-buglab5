#!/usr/bin/env bash
# lru2 五条验收标准的本机核验入口。
# 用法：bash verify/run.sh
# 内容：
#   1. 仓库自带 test_lru2（Makefile / ASan+UBSan）
#   2. 差分对拍（ASan+UBSan，代表容量长序列，与朴素参考 LRU 逐位比顺序）
#   3. 全量验收（-O2）：8..1024 每个容量差分 + 命中率门槛 + 纳秒计时门槛
#   4. 边界/对抗用例（哈希冲突键、负键、更新、NULL、cap=1、clear）
#   5. 编译期容量覆盖 -DLR=4/8/1024
#   6. 同一拐点负载 A/B：修复版 vs git 基线带 >= 缺陷的旧实现
#   7. 整个仓库 20 个组件测试在 ASan 下全部编译 + 自带测试 plain -O2 复核
set -euo pipefail

cd "$(dirname "$0")/.."
ROOT=$PWD
CC=${CC:-gcc}
WARN="-Wall -Wextra -Wshadow -Wconversion"
BASE="-std=c11 -D_POSIX_C_SOURCE=200809L -Iinclude"

mkdir -p build verify/buggy_ref

echo "== [1/7] 仓库自带 test_lru2（Makefile / ASan+UBSan） =="
make MODE=asan build/asan/test_lru2
./build/asan/test_lru2

echo
echo "== [2/7] 差分对拍（ASan+UBSan，代表容量长序列） =="
$CC $BASE -g -O1 $WARN -fsanitize=address,undefined -fno-omit-frame-pointer \
    verify/lru2_check.c src/lru2.c -o build/verify_lru2_check_asan
ASAN_OPTIONS=detect_leaks=1 ./build/verify_lru2_check_asan --correct-only

echo
echo "== [3/7] 全量验收：8..1024 差分 + 命中率 + 纳秒门槛（-O2） =="
$CC $BASE -O2 $WARN verify/lru2_check.c src/lru2.c -o build/verify_lru2_check_o2
./build/verify_lru2_check_o2

echo
echo "== [4/7] 边界与对抗用例（ASan+UBSan 与 -O2） =="
$CC $BASE -g -O1 $WARN -fsanitize=address,undefined -fno-omit-frame-pointer \
    verify/lru2_edge.c src/lru2.c -o build/verify_lru2_edge_asan
ASAN_OPTIONS=detect_leaks=1 ./build/verify_lru2_edge_asan
$CC $BASE -O2 $WARN verify/lru2_edge.c src/lru2.c -o build/verify_lru2_edge_o2
./build/verify_lru2_edge_o2

echo
echo "== [5/7] 编译期容量覆盖 -DLR=4 / 8 / 1024 =="
for L in 4 8 1024; do
    $CC $BASE -DLR=$L -O2 $WARN verify/lru2_lr_override.c src/lru2.c \
        -o build/verify_lru2_lr_$L
    ./build/verify_lru2_lr_$L
done

echo
echo "== [6/7] 同一拐点负载 A/B：修复版 vs git 基线缺陷版 =="
git show HEAD:include/lru2.h > verify/buggy_ref/lru2.h
git show HEAD:src/lru2.c     > verify/buggy_ref/lru2.c

$CC $BASE -O2 $WARN verify/lru2_ab.c src/lru2.c -o build/verify_lru2_ab_fixed
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Iverify/buggy_ref -O2 \
    verify/lru2_ab.c verify/buggy_ref/lru2.c -o build/verify_lru2_ab_buggy

echo "-- 修复版（应全程高命中，退出码 0）："
./build/verify_lru2_ab_fixed > build/ab_fixed.log 2>&1
rc_fixed=$?
tail -3 build/ab_fixed.log
echo "fixed exit=$rc_fixed"

echo "-- 基线缺陷版（应复现命中率塌陷，退出码 2）："
set +e
./build/verify_lru2_ab_buggy > build/ab_buggy.log 2>&1
rc_buggy=$?
set -e
tail -3 build/ab_buggy.log
echo "buggy exit=$rc_buggy"
if [ "$rc_fixed" -ne 0 ]; then echo "A/B FAIL: fixed build did not pass hit-rate gate"; exit 1; fi
if [ "$rc_buggy" -eq 0 ]; then echo "A/B FAIL: baseline buggy build unexpectedly passed"; exit 1; fi

echo
echo "== [7/7] 整仓 ASan 全量编译 + 自带测试 plain -O2 复核 =="
make MODE=asan all >build/make_all_asan.log 2>&1
n_tests=$(find build/asan -maxdepth 1 -type f -name 'test_*' ! -name '*.d' | wc -l)
echo "make MODE=asan all OK ($n_tests test binaries)"
$CC $BASE -O2 $WARN tests/test_lru2.c src/lru2.c -o build/verify_test_lru2_o2
./build/verify_test_lru2_o2

echo
echo "ALL LRU2 VERIFY STEPS PASSED"
