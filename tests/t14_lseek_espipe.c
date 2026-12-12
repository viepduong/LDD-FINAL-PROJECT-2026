/*
 * T14: lseek, pread, pwrite trên thiết bị phải bị từ chối với ESPIPE.
 *
 * Yêu cầu: sbpipe là thiết bị luồng (stream_open, không có .llseek), nên
 * không có vị trí để dịch chuyển: lseek trả -1/ESPIPE trên cả hai thiết bị,
 * pread/pwrite cũng bị từ chối, và dữ liệu trong buffer không bị ảnh hưởng.
 *
 * Chạy trong guest với quyền root, module sbpipe đã nạp.
 */
#include "common.h"
#include <errno.h>
#include <string.h>

static int seek_denied(int fd, off_t off, int whence)	/* 1 nếu -1/ESPIPE */
{
	off_t r;

	errno = 0;
	r = lseek(fd, off, whence);
	return r == (off_t)-1 && errno == ESPIPE;
}

static int pread_denied(int fd)
{
	char c;

	errno = 0;
	return pread(fd, &c, 1, 0) == -1 && errno == ESPIPE;
}

static int pwrite_denied(int fd)
{
	errno = 0;
	return pwrite(fd, "x", 1, 0) == -1 && errno == ESPIPE;
}

int main(void)
{
	char buf0[8], buf1[8];
	int fd0, fd1;
	ssize_t w0, w1, r0, r1;

	test_init("T14", 30);
	drain(0);
	drain(1);
	fd0 = open_dev(0, O_RDWR | O_NONBLOCK);
	fd1 = open_dev(1, O_RDWR | O_NONBLOCK);
	w0 = write(fd0, "abc", 3);
	w1 = write(fd1, "abc", 3);

	CHECK(seek_denied(fd0, 0, SEEK_SET), "sbpipe0: lseek SEEK_SET offset 0 trả ESPIPE");
	CHECK(seek_denied(fd0, 0, SEEK_CUR), "sbpipe0: lseek SEEK_CUR offset 0 trả ESPIPE");
	CHECK(seek_denied(fd0, 0, SEEK_END), "sbpipe0: lseek SEEK_END offset 0 trả ESPIPE");
	CHECK(seek_denied(fd0, 100, SEEK_SET), "sbpipe0: lseek SEEK_SET offset 100 trả ESPIPE");
	CHECK(pread_denied(fd0), "sbpipe0: pread trả ESPIPE");
	CHECK(pwrite_denied(fd0), "sbpipe0: pwrite trả ESPIPE");

	CHECK(seek_denied(fd1, 0, SEEK_SET), "sbpipe1: lseek SEEK_SET offset 0 trả ESPIPE");
	CHECK(seek_denied(fd1, 0, SEEK_CUR), "sbpipe1: lseek SEEK_CUR offset 0 trả ESPIPE");
	CHECK(seek_denied(fd1, 0, SEEK_END), "sbpipe1: lseek SEEK_END offset 0 trả ESPIPE");
	CHECK(seek_denied(fd1, 100, SEEK_SET), "sbpipe1: lseek SEEK_SET offset 100 trả ESPIPE");
	CHECK(pread_denied(fd1), "sbpipe1: pread trả ESPIPE");
	CHECK(pwrite_denied(fd1), "sbpipe1: pwrite trả ESPIPE");

	memset(buf0, 0, sizeof(buf0));
	memset(buf1, 0, sizeof(buf1));
	r0 = read(fd0, buf0, sizeof(buf0));
	r1 = read(fd1, buf1, sizeof(buf1));
	CHECK(w0 == 3 && r0 == 3 && memcmp(buf0, "abc", 3) == 0,
	      "sbpipe0: dữ liệu abc vẫn nguyên");
	CHECK(w1 == 3 && r1 == 3 && memcmp(buf1, "abc", 3) == 0,
	      "sbpipe1: dữ liệu abc vẫn nguyên");

	close(fd0);
	close(fd1);
	return test_done();
}
