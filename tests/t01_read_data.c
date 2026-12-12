/*
 * T01: read khi có dữ liệu.
 * Kiểm tra: read trả tối đa count byte, dữ liệu cũ nhất được đọc trước,
 * và dữ liệu đã đọc bị xóa khỏi buffer.
 */
#include "common.h"

int main(void)
{
	char buf[128];
	int rfd, wfd, e;
	ssize_t w, r;

	test_init("T01", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);

	w = write(wfd, "ABCDEFGH", 8);
	CHECK(w == 8, "write 8 byte: trả về 8");
	/* Ghi không được thì các read sau sẽ ngủ vô hạn, nên dừng sớm. */
	if (w != 8)
		return test_done();

	r = read(rfd, buf, 3);
	CHECK(r == 3, "read(3): trả về đúng 3 byte");
	CHECK(r == 3 && memcmp(buf, "ABC", 3) == 0,
	      "read(3): 3 byte đầu là ABC (cũ nhất đọc trước)");

	r = read(rfd, buf, 100);
	CHECK(r == 5, "read(100): trả về 5 byte còn lại, không chờ đủ 100");
	CHECK(r == 5 && memcmp(buf, "DEFGH", 5) == 0,
	      "read(100): 5 byte còn lại là DEFGH, đúng thứ tự");

	set_nonblock(rfd, 1);
	r = read(rfd, buf, sizeof(buf));
	e = errno;
	CHECK(r == -1 && e == EAGAIN,
	      "buffer rỗng, còn writer, O_NONBLOCK: read trả -1/EAGAIN");

	close(wfd);
	close(rfd);
	return test_done();
}
