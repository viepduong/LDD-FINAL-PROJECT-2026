#!/bin/sh
#
# run_tests.sh - chạy toàn bộ bộ kiểm thử của driver sbpipe.
#
# Việc làm: (1) build module và test nếu có gcc và make; (2) nạp module;
# (3) chạy T01-T15, S1, S2, mỗi test dưới timeout, xóa dmesg trước và quét
# dmesg sau mỗi test; (4) gỡ module và kiểm /proc/devices, /sys/class, /dev
# không còn dấu vết. Thoát 0 chỉ khi mọi mục đạt; 1 nếu có mục FAIL; 2 nếu
# lỗi môi trường (không phải root, thiếu file, build lỗi).
#
# Cách dùng (quyền root):
#   ./run_tests.sh                  chạy đầy đủ (S1 60 s, S2 30 s)
#   ./run_tests.sh --build          chỉ build module và test rồi thoát
#   STRESS_SECONDS=10 S2_SECONDS=10 ./run_tests.sh    chạy nhanh khi phát triển
#   DMESG_OUT=/đường/dẫn ./run_tests.sh              chọn nơi ghi dmesg gộp
#
# Bố cục file: trong repo (driver/sbpipe.ko, tests/bin/*) hoặc phẳng
# (sbpipe.ko và các chương trình t01..t15, s1, s2 cùng thư mục với script).

ROOT=$(cd "$(dirname "$0")" && pwd)
STRESS_SECONDS=${STRESS_SECONDS:-60}
S2_SECONDS=${S2_SECONDS:-30}
export STRESS_SECONDS S2_SECONDS
DMESG_OUT=${DMESG_OUT:-$ROOT/dmesg_last_run.txt}
PATTERN='Oops|BUG|WARNING|lockdep|KASAN|Call Trace|general protection|hung task|blocked for more than|possible circular|inconsistent lock state|sleeping function'

fail_env() {
	echo "LỖI MÔI TRƯỜNG: $*"
	exit 2
}

build() {
	echo "=== Build ==="
	make -C "$ROOT/driver" clean >/dev/null 2>&1
	make -C "$ROOT/driver" || fail_env "build module thất bại"
	mkdir -p "$ROOT/tests/bin"
	for n in 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15 s1 s2; do
		case "$n" in
		s*) src=$(ls "$ROOT"/tests/${n}_*.c 2>/dev/null | head -n 1); name=$n ;;
		*) src=$(ls "$ROOT"/tests/t${n}_*.c 2>/dev/null | head -n 1); name=t$n ;;
		esac
		[ -n "$src" ] || fail_env "không tìm thấy mã nguồn của $name"
		gcc -Wall -Wextra -O2 -static -pthread -o "$ROOT/tests/bin/$name" "$src" ||
			fail_env "build $name thất bại"
	done
	echo "build xong"
}

if [ "$1" = "--build" ]; then
	build
	exit 0
fi

if [ -f "$ROOT/driver/Makefile" ] && command -v gcc >/dev/null 2>&1 &&
   command -v make >/dev/null 2>&1; then
	build
else
	echo "không có gcc/make hoặc không có mã nguồn: dùng chương trình đã biên dịch sẵn"
fi

[ "$(id -u)" = "0" ] || fail_env "cần chạy với quyền root"

if [ -f "$ROOT/driver/sbpipe.ko" ]; then
	KO_DIR="$ROOT/driver"
	BIN_DIR="$ROOT/tests/bin"
elif [ -f "$ROOT/sbpipe.ko" ]; then
	KO_DIR="$ROOT"
	BIN_DIR="$ROOT"
else
	fail_env "không tìm thấy sbpipe.ko"
fi

TMP=$(mktemp -d 2>/dev/null) || TMP=/tmp/sbpipe_run.$$
mkdir -p "$TMP"
SUMMARY="$TMP/summary"
: > "$SUMMARY"
: > "$DMESG_OUT"
FAILED=0

record() {
	printf '%-8s %s\n' "$1" "$2" >> "$SUMMARY"
}

echo "=== Môi trường ==="
uname -a
date
echo "STRESS_SECONDS=$STRESS_SECONDS S2_SECONDS=$S2_SECONDS"
echo "module: $KO_DIR/sbpipe.ko; chương trình: $BIN_DIR"

cd "$KO_DIR" || fail_env "không vào được $KO_DIR"

echo
echo "=== Nạp module ==="
if [ -d /sys/module/sbpipe ]; then
	rmmod sbpipe || fail_env "module sbpipe đang nạp và không gỡ được"
fi
dmesg -C
insmod ./sbpipe.ko || fail_env "insmod sbpipe.ko thất bại"
echo "đã nạp sbpipe"

run_one() {
	name=$1
	tmo=$2
	echo
	echo "=== $name ==="
	if [ ! -x "$BIN_DIR/$name" ]; then
		echo "không tìm thấy chương trình $BIN_DIR/$name"
		record "$name" "FAIL (thiếu file)"
		FAILED=$((FAILED + 1))
		return
	fi
	if [ ! -d /sys/module/sbpipe ]; then
		echo "module sbpipe chưa nạp: nạp lại trước khi chạy $name"
		if ! insmod ./sbpipe.ko; then
			record "$name" "FAIL (không nạp được module)"
			FAILED=$((FAILED + 1))
			return
		fi
	fi
	dmesg -C
	timeout "$tmo" "$BIN_DIR/$name"
	rc=$?
	dmesg > "$TMP/dmesg.$name"
	{ echo "### $name (exit=$rc)"; cat "$TMP/dmesg.$name"; echo; } >> "$DMESG_OUT"
	bad=""
	[ "$rc" -eq 0 ] || bad="exit $rc"
	if grep -Eq "$PATTERN" "$TMP/dmesg.$name"; then
		echo "dmesg có cảnh báo kernel khi chạy $name:"
		grep -E "$PATTERN" "$TMP/dmesg.$name" | head -n 5
		bad="${bad:+$bad, }dmesg có cảnh báo"
	fi
	if [ -z "$bad" ]; then
		record "$name" "PASS"
	else
		record "$name" "FAIL ($bad)"
		FAILED=$((FAILED + 1))
	fi
}

for n in 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15; do
	run_one "t$n" 300
done
run_one s1 $((STRESS_SECONDS + 300))
run_one s2 $((S2_SECONDS + 300))

echo
echo "=== Gỡ module và kiểm tra dấu vết ==="
if [ ! -d /sys/module/sbpipe ]; then
	insmod ./sbpipe.ko 2>/dev/null
fi
dmesg -C
if rmmod sbpipe; then
	record rmmod PASS
else
	record rmmod "FAIL (rmmod thất bại)"
	FAILED=$((FAILED + 1))
fi
if grep -q sbpipe /proc/devices; then
	echo "/proc/devices còn sbpipe:"
	grep sbpipe /proc/devices
	record proc "FAIL (/proc/devices còn sbpipe)"
	FAILED=$((FAILED + 1))
else
	record proc PASS
fi
if [ -e /sys/class/sbpipe ]; then
	echo "/sys/class/sbpipe còn tồn tại"
	record sysfs "FAIL (/sys/class/sbpipe còn)"
	FAILED=$((FAILED + 1))
else
	record sysfs PASS
fi
if ls /dev/sbpipe* >/dev/null 2>&1; then
	echo "/dev còn node:"
	ls -l /dev/sbpipe*
	record dev "FAIL (/dev còn node sbpipe)"
	FAILED=$((FAILED + 1))
else
	record dev PASS
fi
dmesg > "$TMP/dmesg.rmmod"
{ echo "### rmmod"; cat "$TMP/dmesg.rmmod"; echo; } >> "$DMESG_OUT"
if grep -Eq "$PATTERN" "$TMP/dmesg.rmmod"; then
	echo "dmesg có cảnh báo kernel khi gỡ module:"
	grep -E "$PATTERN" "$TMP/dmesg.rmmod" | head -n 5
	record dmesg "FAIL (có cảnh báo khi rmmod)"
	FAILED=$((FAILED + 1))
else
	record dmesg PASS
fi

echo
echo "=== TỔNG KẾT ==="
cat "$SUMMARY"
echo "dmesg gộp của từng test: $DMESG_OUT"
rm -rf "$TMP"
if [ "$FAILED" -eq 0 ]; then
	echo "KẾT QUẢ: ĐẠT TẤT CẢ"
	exit 0
fi
echo "KẾT QUẢ: $FAILED mục FAIL"
exit 1
