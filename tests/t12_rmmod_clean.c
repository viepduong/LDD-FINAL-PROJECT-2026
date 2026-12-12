/*
 * T12: sau khi đóng hết file, rmmod phải sạch.
 *
 * Yêu cầu: hành vi bắt buộc dòng 11 (rmmod sạch khi không còn file mở).
 * Dùng và đóng cả hai thiết bị, rmmod, rồi kiểm ba chỗ: /proc/devices,
 * /sys/class, /dev phải không còn dấu vết. Sau đó lặp insmod/rmmod 20 lần,
 * mỗi vòng kiểm lại. Cuối cùng nạp lại module cho các test sau.
 *
 * Chạy trong guest với quyền root, thư mục hiện tại có sbpipe.ko.
 */
#include "common.h"
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

#define CYCLES	20

static int read_refcnt(void)	/* đọc /sys/module/sbpipe/refcnt, -1 nếu lỗi */
{
	char buf[32];
	ssize_t n;
	int fd;

	fd = open("/sys/module/sbpipe/refcnt", O_RDONLY);
	if (fd < 0)
		return -1;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	return atoi(buf);
}

static int proc_has_sbpipe(void)	/* 1: có, 0: không, -1: lỗi đọc */
{
	char buf[8192];
	size_t len = 0;
	ssize_t n;
	int fd;

	fd = open("/proc/devices", O_RDONLY);
	if (fd < 0)
		return -1;
	while (len < sizeof(buf) - 1) {
		n = read(fd, buf + len, sizeof(buf) - 1 - len);
		if (n < 0) {
			close(fd);
			return -1;
		}
		if (n == 0)
			break;
		len += (size_t)n;
	}
	close(fd);
	buf[len] = '\0';
	return strstr(buf, "sbpipe") != NULL;
}

static int exists(const char *path)
{
	return access(path, F_OK) == 0;
}

static int sh_ok(const char *cmd)	/* 1 nếu lệnh thoát với mã 0 */
{
	int rc = system(cmd);

	return WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
}

static int use_dev(int n)	/* ghi 1 byte rồi đọc lại; 1 nếu đúng */
{
	char path[32], c = 0;
	int fd, ok;

	snprintf(path, sizeof(path), "/dev/sbpipe%d", n);
	fd = open(path, O_RDWR);
	if (fd < 0)
		return 0;
	ok = write(fd, "q", 1) == 1 && read(fd, &c, 1) == 1 && c == 'q';
	close(fd);
	return ok;
}

static int all_up(void)		/* module đang nạp: đủ dấu vết */
{
	return proc_has_sbpipe() == 1 && exists("/sys/class/sbpipe") &&
	       exists("/dev/sbpipe0") && exists("/dev/sbpipe1");
}

static int all_gone(void)	/* module đã gỡ: không còn dấu vết */
{
	return proc_has_sbpipe() == 0 && !exists("/sys/class/sbpipe") &&
	       !exists("/dev/sbpipe0") && !exists("/dev/sbpipe1") &&
	       !exists("/sys/module/sbpipe");
}

int main(void)
{
	int i, ok;
	int bad_ins = 0, bad_up = 0, bad_io = 0, bad_rm = 0, bad_gone = 0;

	test_init("T12", 120);
	drain(0);
	drain(1);

	ok = exists("/sys/module/sbpipe") && exists("./sbpipe.ko");
	CHECK(ok, "chuẩn bị: module đang nạp và có file ./sbpipe.ko");
	if (!ok)
		return test_done();

	CHECK(use_dev(0), "dùng sbpipe0: ghi 1 byte rồi đọc lại đúng, sau đó đóng");
	CHECK(use_dev(1), "dùng sbpipe1: ghi 1 byte rồi đọc lại đúng, sau đó đóng");
	CHECK(read_refcnt() == 0, "đã đóng hết file: refcnt của module bằng 0");

	CHECK(sh_ok("rmmod sbpipe"), "đã đóng hết file: rmmod thành công (mã thoát 0)");
	CHECK(proc_has_sbpipe() == 0, "sau rmmod: /proc/devices không còn sbpipe");
	CHECK(!exists("/sys/class/sbpipe"), "sau rmmod: /sys/class/sbpipe không còn");
	CHECK(!exists("/dev/sbpipe0"), "sau rmmod: /dev/sbpipe0 không còn");
	CHECK(!exists("/dev/sbpipe1"), "sau rmmod: /dev/sbpipe1 không còn");
	CHECK(!exists("/sys/module/sbpipe"), "sau rmmod: /sys/module/sbpipe không còn");

	for (i = 0; i < CYCLES; i++) {
		if (!sh_ok("insmod ./sbpipe.ko")) {
			bad_ins++;
			continue;
		}
		if (!all_up())
			bad_up++;
		if (!use_dev(0) || !use_dev(1))
			bad_io++;
		if (!sh_ok("rmmod sbpipe"))
			bad_rm++;
		if (!all_gone())
			bad_gone++;
	}
	CHECK(bad_ins == 0, "vòng lặp 20 lần: insmod lần nào cũng thành công");
	CHECK(bad_up == 0, "vòng lặp 20 lần: sau insmod đủ /proc/devices, /sys/class, /dev");
	CHECK(bad_io == 0, "vòng lặp 20 lần: sau insmod cả hai thiết bị ghi và đọc đúng");
	CHECK(bad_rm == 0, "vòng lặp 20 lần: rmmod lần nào cũng thành công");
	CHECK(bad_gone == 0, "vòng lặp 20 lần: sau rmmod không còn dấu vết nào");

	if (!exists("/sys/module/sbpipe"))	/* trả trạng thái cho các test sau */
		sh_ok("insmod ./sbpipe.ko");
	CHECK(exists("/sys/module/sbpipe") && all_up(),
	      "kết thúc: module đã được nạp lại cho các test sau");

	return test_done();
}
