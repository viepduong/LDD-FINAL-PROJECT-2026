/*
 * T02: read khi buffer rỗng nhưng còn tiến trình ghi phải ngủ.
 * Kiểm tra: read bị chặn (không trả về) khi chưa có dữ liệu, và tỉnh dậy
 * trả đúng dữ liệu sau khi có tiến trình ghi.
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
	int rfd, wfd, joined;
	ssize_t w;

	test_init("T02", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);

	a.fd = rfd;
	thr_start(&t, reader_fn, &a);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t),
	      "buffer rỗng, còn writer: sau 300 ms read vẫn đang ngủ");

	w = write(wfd, "xyz", 3);
	CHECK(w == 3, "write 3 byte: trả về 3");

	joined = thr_join_timeout(&t, FINISH_MS);
	CHECK(joined == 0, "có dữ liệu: thread đọc tỉnh dậy trong vòng 5 s");
	/* Chưa join được thì t.ret và a.buf chưa có giá trị thật. */
	if (joined != 0)
		return test_done();

	CHECK(t.ret == 3, "read đã ngủ trả về đúng 3 byte");
	CHECK(t.ret == 3 && memcmp(a.buf, "xyz", 3) == 0,
	      "dữ liệu nhận được là xyz");

	close(wfd);
	close(rfd);
	return test_done();
}
