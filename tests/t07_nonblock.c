/*
 * T07: O_NONBLOCK: lẽ ra phải ngủ thì trả -1/EAGAIN ngay, không bị chặn.
 * (a) read khi buffer rỗng nhưng còn writer.
 * (b) write khi buffer đầy: cả khối <= 64 byte lẫn khối > 64 byte.
 * (c) write <= 64 byte khi chỗ trống ít hơn số byte ghi: EAGAIN, không ghi
 *     nửa chừng; sau đó ghi đúng bằng số chỗ trống thì thành công.
 */
#include "common.h"

static char src[200];
static char rbuf[8192];

int main(void)
{
	int rfd, wfd, cap, n, i, e1, e2, e3;
	ssize_t r, w1, w2, w3;
	long long t0, elapsed;

	test_init("T07", 10);
	drain(0);
	/* Mở cả hai đầu ở chế độ nonblocking; fd ghi giữ mở nên còn writer. */
	rfd = open_dev(0, O_RDONLY | O_NONBLOCK);
	wfd = open_dev(0, O_WRONLY | O_NONBLOCK);
	cap = get_cap();

	for (i = 0; i < 200; i++)
		src[i] = pat(i);

	/* (a) Buffer rỗng, còn writer: read không ngủ mà trả EAGAIN. */
	t0 = now_ms();
	r = read(rfd, rbuf, 16);
	e1 = errno;
	elapsed = now_ms() - t0;
	CHECK(r == -1 && e1 == EAGAIN,
	      "(a) rỗng, còn writer: read nonblocking trả -1/EAGAIN");
	CHECK(elapsed < BLOCK_MS, "(a) read nonblocking không bị chặn");

	/* (b) Buffer đầy: write 1 byte và write 200 byte đều trả EAGAIN. */
	n = fill_to(wfd, cap);
	CHECK(n == cap, "chuẩn bị (b): buffer đã đầy đúng cap byte");
	/* Chuẩn bị sai thì các bước sau không còn ý nghĩa. */
	if (n != cap)
		return test_done();

	t0 = now_ms();
	w1 = write(wfd, src, 1);
	e1 = errno;
	w2 = write(wfd, src, 200);
	e2 = errno;
	elapsed = now_ms() - t0;
	CHECK(w1 == -1 && e1 == EAGAIN,
	      "(b) đầy: write 1 byte nonblocking trả -1/EAGAIN");
	CHECK(w2 == -1 && e2 == EAGAIN,
	      "(b) đầy: write 200 byte nonblocking trả -1/EAGAIN");
	CHECK(elapsed < BLOCK_MS, "(b) write nonblocking khi đầy không bị chặn");

	/* (c) Giải phóng 30 byte rồi ghi khối 40 byte: thiếu chỗ nên EAGAIN. */
	r = read(rfd, rbuf, 30);
	CHECK(r == 30, "chuẩn bị (c): đọc ra 30 byte, trống còn 30 byte");
	if (r != 30)
		return test_done();

	t0 = now_ms();
	w1 = write(wfd, src, 40);
	e1 = errno;
	w2 = write(wfd, src, 30);
	w3 = write(wfd, src, 1);
	e3 = errno;
	elapsed = now_ms() - t0;
	CHECK(w1 == -1 && e1 == EAGAIN,
	      "(c) trống 30 byte: write 40 byte nonblocking trả -1/EAGAIN");
	CHECK(w2 == 30,
	      "(c) không ghi nửa chừng: write đúng 30 byte trống thành công");
	CHECK(w3 == -1 && e3 == EAGAIN,
	      "(c) buffer đầy lại: write 1 byte nonblocking trả -1/EAGAIN");
	CHECK(elapsed < BLOCK_MS, "(c) các write nonblocking không bị chặn");

	close(wfd);
	close(rfd);
	return test_done();
}
