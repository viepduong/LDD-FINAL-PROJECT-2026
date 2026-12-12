/*
 * T13: hai thiết bị độc lập, node /dev tự tạo và tự mất.
 *
 * Yêu cầu: sbpipe có hai thiết bị /dev/sbpipe0 và /dev/sbpipe1, mỗi thiết
 * bị có buffer, khóa và hàng đợi riêng; node do kernel tạo, không mknod tay.
 * A: node là file ký tự, major khớp /proc/devices, minor 0 và 1.
 * B: dữ liệu, độ đầy và việc đánh thức của hai thiết bị không ảnh hưởng nhau.
 * C: rmmod thì hai node biến mất, insmod lại thì hai node xuất hiện lại.
 *
 * Chạy trong guest với quyền root, thư mục hiện tại có sbpipe.ko.
 * Kết thúc test, module đang được nạp (cho các test sau).
 */
#include "common.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>

struct rarg {
	int fd;
	char buf[8];
};

static long rd_fn(void *p)
{
	struct rarg *a = p;

	return read(a->fd, a->buf, sizeof(a->buf));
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

static int proc_major(void)	/* số major của sbpipe trong /proc/devices, -1 nếu không có */
{
	char line[128], name[64];
	int maj, found = -1;
	FILE *f;

	f = fopen("/proc/devices", "r");
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%d %63s", &maj, name) == 2 &&
		    strcmp(name, "sbpipe") == 0) {
			found = maj;
			break;
		}
	}
	fclose(f);
	return found;
}

static int node_ok(int n, int maj)	/* /dev/sbpipeN: file ký tự, đúng major và minor */
{
	char path[32];
	struct stat st;

	snprintf(path, sizeof(path), "/dev/sbpipe%d", n);
	if (stat(path, &st) < 0)
		return 0;
	return S_ISCHR(st.st_mode) && (int)major(st.st_rdev) == maj &&
	       (int)minor(st.st_rdev) == n;
}

int main(void)
{
	char buf[64], c;
	int fd0, fd1, rfd0, maj, cap, i, ok;
	long n;
	ssize_t w, r;
	struct thr t;
	struct rarg a;

	test_init("T13", 60);

	ok = exists("/sys/module/sbpipe") && exists("./sbpipe.ko");
	CHECK(ok, "chuẩn bị: module đang nạp và có file ./sbpipe.ko");
	if (!ok)
		return test_done();

	/* A: node do kernel tạo */
	maj = proc_major();
	CHECK(maj > 0, "A: /proc/devices có số major của sbpipe");
	CHECK(node_ok(0, maj), "A: /dev/sbpipe0 là file ký tự, đúng major, minor 0");
	CHECK(node_ok(1, maj), "A: /dev/sbpipe1 là file ký tự, đúng major, minor 1");

	/* B: hai thiết bị độc lập */
	drain(0);
	drain(1);
	cap = get_cap();
	fd0 = open_dev(0, O_RDWR | O_NONBLOCK);
	fd1 = open_dev(1, O_RDWR | O_NONBLOCK);

	w = write(fd0, "AAAA", 4);
	r = read(fd1, &c, 1);
	CHECK(w == 4 && r == -1 && errno == EAGAIN,
	      "B1: ghi vào sbpipe0 thì sbpipe1 vẫn rỗng (read không khối trả EAGAIN)");

	w = write(fd1, "BB", 2);
	r = read(fd0, buf, sizeof(buf));
	CHECK(w == 2 && r == 4 && memcmp(buf, "AAAA", 4) == 0,
	      "B2: sbpipe0 chỉ đọc ra dữ liệu AAAA của riêng nó");
	r = read(fd1, buf, sizeof(buf));
	CHECK(r == 2 && memcmp(buf, "BB", 2) == 0,
	      "B2: sbpipe1 chỉ đọc ra dữ liệu BB của riêng nó");

	n = fill_to(fd0, cap);
	CHECK(n == cap, "B3: lấp đầy sbpipe0 đúng sức chứa");
	for (i = 0; i < 64; i++)
		buf[i] = pat(i);
	w = write(fd1, buf, 64);
	CHECK(w == 64, "B3: sbpipe0 đầy nhưng sbpipe1 vẫn ghi được 64 byte");
	w = write(fd0, "z", 1);
	CHECK(w == -1 && errno == EAGAIN, "B3: sbpipe0 vẫn đầy (ghi không khối trả EAGAIN)");
	memset(buf, 0, sizeof(buf));
	r = read(fd1, buf, sizeof(buf));
	CHECK(r == 64 && verify_pat(buf, 64, 0), "B3: sbpipe1 đọc lại đúng 64 byte vừa ghi");
	drain(0);
	drain(1);

	rfd0 = open_dev(0, O_RDWR);
	memset(&a, 0, sizeof(a));
	a.fd = rfd0;
	thr_start(&t, rd_fn, &a);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t), "B4: reader sbpipe0 đang ngủ khi thiết bị rỗng");
	w = write(fd1, "x", 1);
	msleep(BLOCK_MS);
	CHECK(w == 1 && thr_is_blocked(&t),
	      "B4: ghi vào sbpipe1 không đánh thức reader đang ngủ trên sbpipe0");
	w = write(fd0, "yz", 2);
	CHECK(w == 2 && thr_join_timeout(&t, FINISH_MS) == 0,
	      "B4: ghi vào sbpipe0 thì reader sbpipe0 tỉnh dậy");
	CHECK(t.ret == 2 && memcmp(a.buf, "yz", 2) == 0,
	      "B4: reader sbpipe0 nhận đúng dữ liệu yz của sbpipe0");
	close(rfd0);
	close(fd0);
	close(fd1);
	drain(0);
	drain(1);

	/* C: node tự mất và tự xuất hiện */
	CHECK(sh_ok("rmmod sbpipe"), "C: rmmod thành công khi không còn file mở");
	CHECK(!exists("/dev/sbpipe0") && !exists("/dev/sbpipe1"),
	      "C: sau rmmod hai node /dev tự biến mất, không cần rm");
	CHECK(sh_ok("insmod ./sbpipe.ko"), "C: insmod lại thành công");
	CHECK(exists("/dev/sbpipe0") && exists("/dev/sbpipe1"),
	      "C: sau insmod hai node /dev tự xuất hiện, không cần mknod");
	maj = proc_major();
	CHECK(maj > 0 && node_ok(0, maj) && node_ok(1, maj),
	      "C: node mới đúng loại, major và minor sau khi nạp lại");

	return test_done();
}
