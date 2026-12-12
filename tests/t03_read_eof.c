/*
 * T03: read khi buffer rỗng và không còn tiến trình ghi phải trả 0 (hết file).
 * (a) chưa từng có writer: read trả 0 ngay.
 * (b) reader đang ngủ khi còn writer; writer cuối đóng thì reader tỉnh
 *     dậy và nhận 0.
 * (c) còn dữ liệu mà hết writer: đọc hết dữ liệu trước, sau đó mới trả 0.
 */
#include "common.h"

struct rd_args {
	int fd;
	char buf[16];
};

static struct rd_args a;
static struct thr t;

static long reader_fn(void *p)
{
	struct rd_args *args = p;

	return read(args->fd, args->buf, sizeof(args->buf));
}

int main(void)
{
	char buf[128];
	int rfd, wfd, joined;
	ssize_t w, r;

	test_init("T03", 10);

	/* (a) Chỉ mở đầu đọc, không có writer nào: read trả 0 ngay. */
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	r = read(rfd, buf, 16);
	CHECK(r == 0, "(a) rỗng, chưa có writer nào: read trả về 0 (hết file)");
	close(rfd);

	/* (b) Reader ngủ khi còn writer; writer cuối đóng thì reader nhận 0. */
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);

	a.fd = rfd;
	thr_start(&t, reader_fn, &a);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t),
	      "(b) rỗng, còn writer: sau 300 ms read vẫn đang ngủ");

	close(wfd);
	joined = thr_join_timeout(&t, FINISH_MS);
	CHECK(joined == 0,
	      "(b) writer cuối đóng: thread đọc tỉnh dậy trong vòng 5 s");
	/* Chưa join được thì t.ret chưa có giá trị thật. */
	if (joined != 0)
		return test_done();
	CHECK(t.ret == 0, "(b) thread tỉnh dậy nhận 0 (hết file)");
	close(rfd);

	/* (c) Còn dữ liệu rồi hết writer: đọc hết dữ liệu trước, sau đó 0. */
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);

	w = write(wfd, "ABC", 3);
	CHECK(w == 3, "(c) write 3 byte: trả về 3");
	close(wfd);

	r = read(rfd, buf, 16);
	CHECK(r == 3, "(c) hết writer nhưng còn dữ liệu: read trả về 3 byte");
	CHECK(r == 3 && memcmp(buf, "ABC", 3) == 0,
	      "(c) 3 byte đọc được là ABC");

	r = read(rfd, buf, 16);
	CHECK(r == 0, "(c) dữ liệu đã hết, không còn writer: read trả về 0");
	close(rfd);

	return test_done();
}
