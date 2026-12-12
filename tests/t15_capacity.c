/*
 * T15: tham số capacity và vòng ring.
 *
 * Yêu cầu: capacity mặc định 4096 byte; capacity=128 chạy được; capacity
 * nhỏ hơn 64 thì insmod phải thất bại (64 là biên được chấp nhận); ghi và
 * đọc nhiều vòng qua điểm wrap thì dữ liệu vẫn đúng thứ tự.
 *
 * Dung lượng được đo bằng cách ghi từng byte cho tới khi gặp EAGAIN.
 * Test gỡ và nạp lại module nhiều lần với các tham số khác nhau, cuối cùng
 * nạp lại module với tham số mặc định cho các test sau.
 *
 * Chạy trong guest với quyền root, thư mục hiện tại có sbpipe.ko.
 * Hai thông báo lỗi "insmod: ERROR ... Invalid parameters" là bình thường.
 */
#include "common.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

static int exists(const char *path)
{
	return access(path, F_OK) == 0;
}

static int sh_ok(const char *cmd)	/* 1 nếu lệnh thoát với mã 0 */
{
	int rc = system(cmd);

	return WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
}

static int sh_refused(const char *cmd)	/* 1 nếu lệnh chạy được nhưng thoát với mã khác 0 */
{
	int rc = system(cmd);

	return WIFEXITED(rc) && WEXITSTATUS(rc) != 0 && WEXITSTATUS(rc) != 127;
}

static int reload(const char *params)	/* gỡ module nếu đang nạp, rồi nạp lại; 1 nếu thành công */
{
	char cmd[128];

	if (exists("/sys/module/sbpipe"))
		sh_ok("rmmod sbpipe");
	snprintf(cmd, sizeof(cmd), "insmod ./sbpipe.ko %s", params);
	return sh_ok(cmd);
}

static int read_param(void)	/* giá trị tham số capacity qua sysfs, -1 nếu lỗi */
{
	char buf[32];
	ssize_t n;
	int fd;

	fd = open("/sys/module/sbpipe/parameters/capacity", O_RDONLY);
	if (fd < 0)
		return -1;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	return atoi(buf);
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

static int measure_cap(int n)	/* ghi từng 1 byte tới khi EAGAIN, đếm, rồi rút cạn */
{
	char c = 'x';
	int fd, cnt = 0;

	drain(n);
	fd = open_dev(n, O_RDWR | O_NONBLOCK);
	while (cnt < 100000 && write(fd, &c, 1) == 1)
		cnt++;
	close(fd);
	drain(n);
	return cnt;
}

/*
 * Ghi khối 61 byte, đọc khối 47 byte, xen kẽ, cho tới khi đã ghi 5 lần
 * dung lượng; rồi đọc nốt. Hai kích thước không chia hết dung lượng nên
 * dữ liệu vắt qua điểm wrap nhiều lần. 1 nếu mọi byte đúng thứ tự và đủ.
 */
static int wrap_test(int n, int cap)
{
	char w[61], r[47];
	long wpos = 0, rpos = 0;
	ssize_t k;
	int fd, i, iter = 0, ok = 1;

	drain(n);
	fd = open_dev(n, O_RDWR | O_NONBLOCK);
	while (ok && wpos < 5L * cap && iter++ < 100000) {
		for (i = 0; i < (int)sizeof(w); i++)
			w[i] = pat(wpos + i);
		k = write(fd, w, sizeof(w));
		if (k == (ssize_t)sizeof(w))
			wpos += sizeof(w);
		else if (!(k == -1 && errno == EAGAIN))
			ok = 0;
		k = read(fd, r, sizeof(r));
		if (k > 0) {
			if (!verify_pat(r, k, rpos))
				ok = 0;
			rpos += k;
		} else if (!(k == -1 && errno == EAGAIN)) {
			ok = 0;
		}
	}
	while (ok && (k = read(fd, r, sizeof(r))) > 0) {
		if (!verify_pat(r, k, rpos))
			ok = 0;
		rpos += k;
	}
	close(fd);
	return ok && wpos >= 5L * cap && rpos == wpos;
}

int main(void)
{
	int ok;

	test_init("T15", 120);

	ok = exists("/sys/module/sbpipe") && exists("./sbpipe.ko");
	CHECK(ok, "chuẩn bị: module đang nạp và có file ./sbpipe.ko");
	if (!ok)
		return test_done();

	/* A: mặc định (module đang nạp không tham số) */
	CHECK(read_param() == 4096, "mặc định: tham số capacity đọc ra 4096");
	CHECK(measure_cap(0) == 4096, "mặc định: sbpipe0 chứa đúng 4096 byte");
	CHECK(measure_cap(1) == 4096, "mặc định: sbpipe1 chứa đúng 4096 byte");
	CHECK(wrap_test(0, 4096), "mặc định: sbpipe0 đúng dữ liệu qua nhiều vòng wrap");
	CHECK(wrap_test(1, 4096), "mặc định: sbpipe1 đúng dữ liệu qua nhiều vòng wrap");

	/* B: capacity=128 */
	CHECK(reload("capacity=128"), "capacity=128: insmod thành công");
	CHECK(read_param() == 128, "capacity=128: tham số đọc ra 128");
	CHECK(measure_cap(0) == 128, "capacity=128: sbpipe0 chứa đúng 128 byte");
	CHECK(measure_cap(1) == 128, "capacity=128: sbpipe1 chứa đúng 128 byte");
	CHECK(wrap_test(0, 128), "capacity=128: đúng dữ liệu qua nhiều vòng wrap");

	/* C: biên 64 được chấp nhận */
	CHECK(reload("capacity=64"), "capacity=64 (biên): insmod thành công");
	CHECK(read_param() == 64, "capacity=64: tham số đọc ra 64");
	CHECK(measure_cap(0) == 64, "capacity=64: sbpipe0 chứa đúng 64 byte");
	CHECK(wrap_test(0, 64), "capacity=64: đúng dữ liệu qua nhiều vòng wrap");

	/* D: dưới 64 bị từ chối, không để lại dấu vết */
	sh_ok("rmmod sbpipe");
	CHECK(sh_refused("insmod ./sbpipe.ko capacity=63"),
	      "capacity=63: insmod bị từ chối (mã thoát khác 0)");
	CHECK(!exists("/sys/module/sbpipe"), "capacity=63: module không nằm lại trong kernel");
	CHECK(proc_major() < 0 && !exists("/sys/class/sbpipe") &&
	      !exists("/dev/sbpipe0") && !exists("/dev/sbpipe1"),
	      "capacity=63: không để lại major, class, node");
	CHECK(sh_refused("insmod ./sbpipe.ko capacity=0") && !exists("/sys/module/sbpipe"),
	      "capacity=0: insmod bị từ chối và module không còn");

	/* E: trả về trạng thái mặc định cho các test sau */
	if (exists("/sys/module/sbpipe"))
		sh_ok("rmmod sbpipe");
	sh_ok("insmod ./sbpipe.ko");
	CHECK(exists("/sys/module/sbpipe") && read_param() == 4096,
	      "kết thúc: module nạp lại với capacity mặc định 4096");

	return test_done();
}
