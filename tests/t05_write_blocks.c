/*
 * T05: write khi buffer đầy phải ngủ, và tỉnh dậy khi reader giải phóng chỗ.
 * Làm đầy buffer, một thread ghi 40 byte (<= 64, ghi nguyên khối) phải ngủ.
 * Reader đọc ra 100 byte thì thread tỉnh dậy ghi đủ 40 byte, và dữ liệu
 * trong buffer vẫn đúng thứ tự.
 */
#include "common.h"

struct wr_args {
	int fd;
	char buf[40];
};

static struct wr_args a;
static struct thr t;
static char rbuf[8192];

static long writer_fn(void *p)
{
	struct wr_args *args = p;

	return write(args->fd, args->buf, 40);
}

int main(void)
{
	int rfd, wfd, cap, n, i, joined, ok;
	ssize_t r;

	test_init("T05", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);
	cap = get_cap();

	/* Làm đầy buffer: ghi pat(0) .. pat(cap - 1). */
	n = fill_to(wfd, cap);
	CHECK(n == cap, "chuẩn bị: buffer đã đầy đúng cap byte");
	/* Chuẩn bị sai thì các bước sau không còn ý nghĩa. */
	if (n != cap)
		return test_done();

	/* 40 byte của writer nối tiếp mẫu: pat(cap) .. pat(cap + 39). */
	a.fd = wfd;
	for (i = 0; i < 40; i++)
		a.buf[i] = pat(cap + i);

	thr_start(&t, writer_fn, &a);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t),
	      "buffer đầy: sau 300 ms write 40 byte vẫn đang ngủ");

	/* Giải phóng chỗ: đọc ra 100 byte (đủ chỗ cho khối 40 byte). */
	r = read(rfd, rbuf, 100);
	CHECK(r == 100, "reader đọc ra 100 byte, giải phóng chỗ trong buffer");
	CHECK(r == 100 && verify_pat(rbuf, r, 0) == 1,
	      "100 byte đọc ra là pat(0) .. pat(99) (cũ nhất đọc trước)");

	joined = thr_join_timeout(&t, FINISH_MS);
	CHECK(joined == 0,
	      "có chỗ trống: thread ghi tỉnh dậy trong vòng 5 s");
	/* Chưa join được thì t.ret chưa có giá trị thật. */
	if (joined != 0)
		return test_done();
	CHECK(t.ret == 40, "write đã ngủ ghi đủ 40 byte");

	/* Phần còn lại: pat(100) .. pat(cap - 1) rồi pat(cap) .. pat(cap + 39). */
	r = read(rfd, rbuf, sizeof(rbuf));
	CHECK(r == cap - 60, "read lấy ra phần còn lại: cap - 60 byte");
	ok = (r == cap - 60) && (verify_pat(rbuf, r, 100) == 1);
	CHECK(ok, "phần còn lại đúng thứ tự: 40 byte của writer nằm sau dữ liệu cũ");

	close(wfd);
	close(rfd);
	return test_done();
}
