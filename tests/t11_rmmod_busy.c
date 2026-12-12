/*
 * T11: rmmod khi còn file đang mở phải bị từ chối.
 * Giữ một fd mở trên /dev/sbpipe0, đo refcnt của module (sysfs), rồi chạy
 * rmmod: phải thất bại, module vẫn còn và fd vẫn dùng được. Đóng fd thì
 * refcnt trở về giá trị ban đầu.
 * Nếu refcnt không tăng (thiếu .owner) thì rmmod sẽ gỡ module ngay dưới
 * chân fd đang mở, nên test dừng trước khi gọi rmmod.
 */
#include "common.h"
#include <sys/wait.h>

/* Đọc /sys/module/sbpipe/refcnt; trả -1 nếu không đọc được. */
static int read_refcnt(void)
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

int main(void)
{
	char c;
	int fd, base, held, rc, after;
	ssize_t w, r;

	test_init("T11", 10);
	drain(0);

	base = read_refcnt();
	CHECK(base >= 0, "chuẩn bị: đọc được /sys/module/sbpipe/refcnt");
	if (base < 0)
		return test_done();

	/* Giữ một file mở (đọc và ghi) trên /dev/sbpipe0. */
	fd = open_dev(0, O_RDWR);
	held = read_refcnt();
	CHECK(held > base, "còn file đang mở: refcnt của module tăng");
	/* Không tăng thì rmmod sẽ thành công, nên dừng trước khi gọi nó. */
	if (held <= base)
		return test_done();

	/* rmmod phải thất bại: thoát với mã khác 0 (127 là không tìm thấy lệnh). */
	rc = system("rmmod sbpipe");
	CHECK(WIFEXITED(rc) && WEXITSTATUS(rc) != 0 && WEXITSTATUS(rc) != 127,
	      "còn file đang mở: lệnh rmmod bị từ chối (thoát với mã khác 0)");
	CHECK(access("/sys/module/sbpipe", F_OK) == 0,
	      "sau rmmod bị từ chối: module vẫn còn trong /sys/module");

	/* Thiết bị vẫn dùng được qua fd đang mở. */
	w = write(fd, "k", 1);
	CHECK(w == 1, "sau rmmod bị từ chối: ghi 1 byte qua fd đang mở trả về 1");
	r = read(fd, &c, 1);
	CHECK(r == 1 && c == 'k',
	      "sau rmmod bị từ chối: đọc lại đúng byte vừa ghi");

	close(fd);
	after = read_refcnt();
	CHECK(after == base, "đóng file: refcnt trở về giá trị ban đầu");

	return test_done();
}
