/*
 * T06: write <= 64 byte phải lưu nguyên khối, không bao giờ ghi nửa chừng.
 * Buffer chỉ còn 10 byte trống, ghi một khối 64 byte:
 *  - O_NONBLOCK: trả -1/EAGAIN, không byte nào được lưu.
 *  - blocking: ngủ; trống 63 byte vẫn ngủ; trống đủ 64 byte mới ghi đủ 64.
 */
#include "common.h"

struct wr_args {
	int fd;
	char buf[64];
};

static struct wr_args a;
static struct thr t;
static char rbuf[8192];

static long writer_fn(void *p)
{
	struct wr_args *args = p;

	return write(args->fd, args->buf, 64);
}

int main(void)
{
	int rfd, wfd, cap, n, i, e, joined, ok;
	ssize_t w, r;

	test_init("T06", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);
	cap = get_cap();

	/* Buffer chứa pat(0) .. pat(cap - 11), còn trống 10 byte. */
	n = fill_to(wfd, cap - 10);
	CHECK(n == cap - 10,
	      "chuẩn bị: ghi được cap - 10 byte, còn trống 10 byte");
	/* Chuẩn bị sai thì các bước sau không còn ý nghĩa. */
	if (n != cap - 10)
		return test_done();

	/* Khối 64 byte nối tiếp mẫu: pat(cap - 10) .. pat(cap + 53). */
	a.fd = wfd;
	for (i = 0; i < 64; i++)
		a.buf[i] = pat(cap - 10 + i);

	/* (1) O_NONBLOCK: trống 10 < 64 nên trả EAGAIN, không ghi nửa chừng. */
	set_nonblock(wfd, 1);
	w = write(wfd, a.buf, 64);
	e = errno;
	set_nonblock(wfd, 0);
	CHECK(w == -1 && e == EAGAIN,
	      "trống 10 byte: write 64 byte nonblocking trả -1/EAGAIN");

	/* (2) Blocking: thread ghi 64 byte phải ngủ. */
	thr_start(&t, writer_fn, &a);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t),
	      "trống 10 byte: sau 300 ms write 64 byte blocking vẫn đang ngủ");

	/* (3) Đọc 53 byte: trống 63, thiếu 1 byte nên write vẫn phải ngủ. */
	r = read(rfd, rbuf, 53);
	CHECK(r == 53, "reader đọc ra 53 byte, trống còn 63 byte");
	CHECK(r == 53 && verify_pat(rbuf, r, 0) == 1,
	      "53 byte đọc ra là pat(0) .. pat(52) (cũ nhất đọc trước)");
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t),
	      "trống 63 byte: write 64 byte vẫn ngủ, không ghi nửa chừng");

	/* (4) Đọc thêm 1 byte: trống đủ 64 nên write được đánh thức và ghi đủ. */
	r = read(rfd, rbuf, 1);
	CHECK(r == 1 && verify_pat(rbuf, r, 53) == 1,
	      "reader đọc thêm 1 byte là pat(53), trống đủ 64 byte");

	joined = thr_join_timeout(&t, FINISH_MS);
	CHECK(joined == 0,
	      "trống đủ 64 byte: thread ghi tỉnh dậy trong vòng 5 s");
	/* Chưa join được thì t.ret chưa có giá trị thật. */
	if (joined != 0)
		return test_done();
	CHECK(t.ret == 64, "write đã ngủ ghi đủ 64 byte một lần");

	/* (5) Buffer phải đầy lại: pat(54) .. pat(cap + 53), liên tục. */
	r = read(rfd, rbuf, sizeof(rbuf));
	CHECK(r == cap, "read lấy ra phần còn lại: đúng cap byte");
	ok = (r == cap) && (verify_pat(rbuf, r, 54) == 1);
	CHECK(ok, "phần còn lại đúng thứ tự: khối 64 byte nằm trọn sau dữ liệu cũ");

	close(wfd);
	close(rfd);
	return test_done();
}
