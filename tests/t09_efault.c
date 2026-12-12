/*
 * T09: con trỏ user không hợp lệ: read/write trả -EFAULT, buffer không đổi.
 * Hai loại con trỏ sai:
 *  - (void *)1: địa chỉ không được ánh xạ.
 *  - vùng mmap hai trang rồi munmap trang sau, buffer vắt qua ranh giới:
 *    4 byte đầu hợp lệ, phần còn lại không (copy dở chừng rồi gặp lỗi).
 * Sau mỗi lần EFAULT, buffer phải vẫn chứa đúng 8 byte ABCDEFGH đã ghi sẵn:
 * không mất byte (read) và không thừa byte (write).
 * Fd đọc mở O_NONBLOCK để driver lỗi cho FAIL thay vì treo.
 */
#include "common.h"
#include <sys/mman.h>

/* Ghi sẵn 8 byte ABCDEFGH vào thiết bị. */
static int put_abcdefgh(int wfd)
{
	return write(wfd, "ABCDEFGH", 8) == 8;
}

/*
 * Kiểm tra thiết bị chứa đúng 8 byte ABCDEFGH (đọc ra hết), rồi rỗng.
 * Đọc nonblocking: buffer rỗng thì trả EAGAIN, không ngủ.
 */
static int holds_exactly_abcdefgh(int rfd)
{
	char buf[64];
	ssize_t r;
	int e;

	r = read(rfd, buf, sizeof(buf));
	if (r != 8 || memcmp(buf, "ABCDEFGH", 8) != 0)
		return 0;
	r = read(rfd, buf, sizeof(buf));
	e = errno;
	return r == -1 && e == EAGAIN;
}

int main(void)
{
	int rfd, wfd, e, ok;
	long pg;
	char *base, *edge;
	ssize_t r, w;
	void *volatile bad = (void *)1;

	test_init("T09", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY | O_NONBLOCK);
	wfd = open_dev(0, O_WRONLY);

	/*
	 * Vùng 2 trang, bỏ ánh xạ trang sau. edge cách ranh giới 4 byte:
	 * 4 byte đầu nằm trong trang hợp lệ, byte thứ 5 trở đi thì không.
	 */
	pg = sysconf(_SC_PAGESIZE);
	base = mmap(NULL, 2 * pg, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (base == MAP_FAILED) {
		perror("mmap");
		exit(2);
	}
	if (munmap(base + pg, pg) != 0) {
		perror("munmap");
		exit(2);
	}
	edge = base + pg - 4;
	memcpy(edge, "WXYZ", 4);

	/* (a) read vào (void *)1: EFAULT, dữ liệu không bị lấy mất. */
	ok = put_abcdefgh(wfd);
	CHECK(ok, "chuẩn bị (a): ghi sẵn 8 byte ABCDEFGH");
	if (!ok)
		return test_done();
	r = read(rfd, bad, 8);
	e = errno;
	CHECK(r == -1 && e == EFAULT,
	      "(a) read vào con trỏ sai (void *)1 trả -1/EFAULT");
	CHECK(holds_exactly_abcdefgh(rfd),
	      "(a) sau EFAULT: buffer vẫn nguyên 8 byte ABCDEFGH, không mất byte");

	/* (b) read vào buffer vắt qua ranh giới: copy dở chừng rồi lỗi. */
	ok = put_abcdefgh(wfd);
	CHECK(ok, "chuẩn bị (b): ghi sẵn 8 byte ABCDEFGH");
	if (!ok)
		return test_done();
	r = read(rfd, edge, 8);
	e = errno;
	CHECK(r == -1 && e == EFAULT,
	      "(b) read vào buffer vắt qua trang đã munmap trả -1/EFAULT");
	CHECK(holds_exactly_abcdefgh(rfd),
	      "(b) sau EFAULT: buffer vẫn nguyên 8 byte ABCDEFGH, không mất byte");

	/* (c) write từ (void *)1: EFAULT, không lưu byte nào. */
	ok = put_abcdefgh(wfd);
	CHECK(ok, "chuẩn bị (c): ghi sẵn 8 byte ABCDEFGH");
	if (!ok)
		return test_done();
	w = write(wfd, bad, 8);
	e = errno;
	CHECK(w == -1 && e == EFAULT,
	      "(c) write từ con trỏ sai (void *)1 trả -1/EFAULT");
	CHECK(holds_exactly_abcdefgh(rfd),
	      "(c) sau EFAULT: buffer vẫn nguyên 8 byte ABCDEFGH, không thừa byte");

	/* (d) write từ buffer vắt qua ranh giới: copy dở chừng rồi lỗi. */
	ok = put_abcdefgh(wfd);
	CHECK(ok, "chuẩn bị (d): ghi sẵn 8 byte ABCDEFGH");
	if (!ok)
		return test_done();
	w = write(wfd, edge, 8);
	e = errno;
	CHECK(w == -1 && e == EFAULT,
	      "(d) write từ buffer vắt qua trang đã munmap trả -1/EFAULT");
	CHECK(holds_exactly_abcdefgh(rfd),
	      "(d) sau EFAULT: buffer vẫn nguyên 8 byte ABCDEFGH, không thừa byte");

	close(wfd);
	close(rfd);
	return test_done();
}
