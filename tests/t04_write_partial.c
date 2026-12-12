/*
 * T04: write khi còn chỗ trống phải lưu nhiều byte nhất có thể.
 * Buffer chỉ còn 10 byte trống, ghi 200 byte (> 64, được ghi một phần):
 * write phải lưu đúng 10 byte đầu, trả về 10 và không bị chặn.
 */
#include "common.h"

static char rbuf[8192];

int main(void)
{
	char big[200];
	int rfd, wfd, cap, n, i, e, ok;
	ssize_t w, r;
	long long t0, elapsed;

	test_init("T04", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);
	cap = get_cap();

	/* Làm đầy buffer, chỉ chừa 10 byte trống. */
	n = fill_to(wfd, cap - 10);
	CHECK(n == cap - 10, "chuẩn bị: ghi được cap - 10 byte, còn trống 10 byte");
	/* Chuẩn bị sai thì các bước sau không còn ý nghĩa. */
	if (n != cap - 10)
		return test_done();

	/* 200 byte nối tiếp mẫu: 10 byte đầu sẽ khớp với phần mẫu còn thiếu. */
	for (i = 0; i < 200; i++)
		big[i] = pat(cap - 10 + i);

	t0 = now_ms();
	w = write(wfd, big, 200);
	elapsed = now_ms() - t0;
	CHECK(w == 10, "write 200 byte khi chỉ còn 10 byte trống: trả về 10");
	CHECK(elapsed < BLOCK_MS, "write một phần không bị chặn (dưới 300 ms)");

	/* Buffer phải đầy đúng bằng capacity: ghi thêm 1 byte trả EAGAIN. */
	set_nonblock(wfd, 1);
	w = write(wfd, big, 1);
	e = errno;
	CHECK(w == -1 && e == EAGAIN,
	      "buffer đã đầy: write nonblocking trả -1/EAGAIN");

	/* Đọc ra toàn bộ và kiểm mẫu liên tục pat(0) .. pat(cap - 1). */
	r = read(rfd, rbuf, sizeof(rbuf));
	CHECK(r == cap, "read lấy ra đúng cap byte (buffer đã đầy)");
	ok = (r == cap) && (verify_pat(rbuf, r, 0) == 1);
	CHECK(ok, "nội dung là mẫu liên tục: 10 byte lưu thêm là 10 byte đầu của dữ liệu ghi");

	close(wfd);
	close(rfd);
	return test_done();
}
