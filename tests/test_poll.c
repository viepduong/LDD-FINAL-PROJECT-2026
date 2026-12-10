#define _GNU_SOURCE /* fix(tests): Khai báo _POSIX_C_SOURCE 200809L tránh lỗi biên dịch clock_gettime và nanosleep */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEV_PATH "/dev/sbpipe0"
#define CHUNK    64
#define SHORT_MS 300
#define LONG_MS  2000
#define TOL_MS   150 /* Thời gian sai số cho phép */

static int failures = 0;

/* Macro: in PASS/FAIL theo điều kiện và đếm số lỗi */
#define CHECK(cond, name) \
do { \
	if(cond) \
		printf("PASS: %s\n", name); \
	else { \
		printf("FAIL: %s\n", name); \
		failures++; \
	} \
} while (0)

/* Trả về thời gian monotonic (mili giây), dùng để đo khoảng chờ */
static long long now_ms(void) 
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Ngủ đúng số mili giây cho trước */
static void sleep_ms(int ms) 
{
	struct timespec ts;
	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (ms % 1000) * 1000000L;
	nanosleep(&ts, NULL);
}

/* Đọc đến EOF. Chỉ gọi khi không còn writer nào đang mở. */
static void drain(void) 
{
	char buf[4096];
	int fd = open(DEV_PATH, O_RDONLY);
	if (fd < 0)
		return;
	while (read(fd, buf, sizeof(buf)) > 0);
	close(fd);
}

/* Mở writer trước, reader sau; trả 0 nếu cả hai thành công */
static int open_pair(int *wfd, int *rfd) 
{
	*wfd = open(DEV_PATH, O_WRONLY);
	if (*wfd < 0)
		return -1;

	*rfd = open(DEV_PATH, O_RDONLY);
	if (*rfd < 0) {
		close(*wfd);
		return -1;
	}
	return 0;
}

/* Bọc poll() cho một fd; trả về giá trị của poll và revents qua con trỏ */
static int poll_fd(int fd, short events, int timeout_ms, short *revents)
{
	struct pollfd p;
	int ret;

	p.fd = fd;
	p.events = events;
	p.revents = 0;
	ret = poll(&p, 1, timeout_ms);
	*revents = p.revents;
	return ret;
}

/* Đọc capacity hiện tại của driver từ sysfs, mặc định 4096 nếu lỗi */
static size_t read_capacity(void) {
	size_t capacity = 4096;
	FILE *f = fopen("/sys/module/sbpipe/parameters/capacity", "r");
	if (f) {
		if (fscanf(f, "%zu", &capacity) != 1)
			capacity = 4096;
		fclose(f);
	}

	return capacity;
}

/* Ghi hết len byte, lặp khi write chỉ ghi được một phần */
static int write_full(int fd, const char *data, size_t len)
{
	while (len > 0) {
		ssize_t w = write(fd, data, len);
		if (w < 0)
			return -1;
		data += w;
		len  -= (size_t)w;
	}

	return 0;
}

/* Lấp đầy buffer bằng các khối 64 byte (mỗi khối ghi nguyên khối) */
static int fill_buffer(int w, size_t cap)
{
	char chunk[CHUNK];
	size_t i;

	memset(chunk, 'F', sizeof(chunk));
	for (i = 0; i < cap / CHUNK; i++) {
		if (write_full(w, chunk, CHUNK) != 0)
			return -1;
	}
	return 0;
}

/* Loại thao tác mà thread phụ sẽ thực hiện */
enum job_op { OP_READ_CHUNK, OP_WRITE_10, OP_CLOSE };

/* Mô tả một việc cho thread phụ: fd, thời gian chờ trước, thao tác */
struct job {
	int fd;
	int delay_ms;
	enum job_op op;
};

/* Hàm chạy trong thread phụ: ngủ rồi thực hiện thao tác đã chọn */
static void *job_run(void *arg)
{
	struct job *j = arg;
	char buf[CHUNK];

	memset(buf, 'x', sizeof(buf));
	sleep_ms(j->delay_ms);
	switch (j->op) {
	case OP_READ_CHUNK:
		(void)read(j->fd, buf, CHUNK);
		break;
	case OP_WRITE_10:
		(void)write(j->fd, buf, 10);
		break;
	case OP_CLOSE:
		close(j->fd);
		break;
	}
	return NULL;
}

/* P1: buffer rỗng, có writer, poll(POLLIN) phải hết timeout và trả 0 */
static void test_p1_empty_timeout(void)
{
	int wfd, rfd, ret;
	short revents = 0;
	long long t0, dt;

	drain();
	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P1 mở thiết bị");
		return;
	}
	t0 = now_ms();
	ret= poll_fd(rfd, POLLIN, SHORT_MS, &revents);
	dt = now_ms() - t0;
	CHECK(ret == 0, "P1 rỗng, có writer: poll hết timeout trả 0");
	CHECK(!(revents & POLLIN), "P1 rỗng: không có POLLIN");
	CHECK(dt >= SHORT_MS - TOL_MS && dt <= SHORT_MS + TOL_MS,
	      "P1 rỗng: thời gian chờ đúng timeout");
	close(rfd);
	close(wfd);
	drain();
}

/* P2: buffer rỗng, poll trên writer phải có POLLOUT và không có POLLIN */
static void test_p2_empty_writable(void)
{
	int wfd, rfd, ret;
	short revents = 0;

	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P2 mở thiết bị");
		return;
	}

	ret= poll_fd(rfd, POLLOUT, SHORT_MS, &revents);
	CHECK(ret == 1, "P2 rỗng: poll trả 1");
	CHECK(revents & POLLOUT, "P2 rỗng: có POLLOUT");
	CHECK(!(revents & POLLIN), "P2 rỗng: không có POLLIN");
	close(rfd);
	close(wfd);
	drain();
}

/* P3: ghi 10 byte rồi poll không chờ, phải có cả POLLIN và POLLOUT */
static void test_p3_data_readable(void)
{
	int wfd, rfd, ret;
	short revents = 0;

	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P3 mở thiết bị");
		return;
	}

	if (write(wfd, "0123456789", 10) != 10) {
		CHECK(0, "P3 ghi 10 byte");
		goto out;
	}
	
	ret = poll_fd(rfd, POLLIN | POLLOUT, 0, &revents);
	CHECK(ret == 1, "P3 có dữ liệu: poll trả 1 ngay");
	CHECK(revents & POLLIN, "P3 có dữ liệu: có POLLIN");
	CHECK(revents & POLLOUT, "P3 có dữ liệu (chưa đầy): có POLLOUT");
out: 
	close(rfd);
	close(wfd);
	drain();
}

/* P4: buffer đầy, poll phải có POLLIN nhưng không có POLLOUT */
static void test_p4_full_not_writable(void)
{
	int wfd, rfd, ret;
	short revents = 0;
	size_t cap = read_capacity();

	drain();
	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P4 mở thiết bị");
		return;
	}
	if (fill_buffer(wfd, cap) != 0) {
		CHECK(0, "P4 lấp đầy buffer");
		goto out;
	}
	ret = poll_fd(wfd, POLLIN | POLLOUT, 0, &revents);
	CHECK(ret == 1, "P4 đầy: poll trả 1 (vì có POLLIN)");
	CHECK(revents & POLLIN, "P4 đầy: có POLLIN");
	CHECK(!(revents & POLLOUT), "P4 đầy: không có POLLOUT");
out:
	close(rfd);
	close(wfd);
	drain();
}

/* P5: buffer đầy, poll(POLLOUT) đang chặn phải được đánh thức khi thread đọc */
static void test_p5_block_then_writable(void)
{
	int wfd, rfd, ret;
	short revents = 0;
	long long t0, dt;
	pthread_t t;
	struct job j;
	size_t cap = read_capacity();

	drain();
	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P5 mở thiết bị");
		return;
	}
	if (fill_buffer(wfd, cap) != 0) {
		CHECK(0, "P5 lấp đầy buffer");
		goto out;
	}
	j.fd = rfd;
	j.delay_ms = SHORT_MS;
	j.op = OP_READ_CHUNK;
	if (pthread_create(&t, NULL, job_run, &j) != 0) {
		CHECK(0, "P5 tạo thread");
		goto out;
	}
	t0 = now_ms();
	ret = poll_fd(wfd, POLLOUT, LONG_MS, &revents);
	dt = now_ms() - t0;
	pthread_join(t, NULL);
	CHECK(ret > 0, "P5 chặn rồi đánh thức: poll trả > 0");
	CHECK(revents & POLLOUT, "P5 chặn rồi đánh thức: có POLLOUT");
	CHECK(dt >= SHORT_MS - TOL_MS && dt < LONG_MS,
	      "P5 đánh thức đúng lúc đọc (không phải timeout)");
out:
	close(rfd);
	close(wfd);
	drain();
}

/* P6: buffer rỗng, poll(POLLIN) đang chặn phải được đánh thức khi thread ghi */
static void test_p6_block_then_readable(void)
{
	int wfd, rfd, ret;
	short revents = 0;
	long long t0, dt;
	pthread_t t;
	struct job j;

	drain();
	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P6 mở thiết bị");
		return;
	}
	j.fd = wfd;
	j.delay_ms = SHORT_MS;
	j.op = OP_WRITE_10;
	if (pthread_create(&t, NULL, job_run, &j) != 0) {
		CHECK(0, "P6 tạo thread");
		goto out;
	}
	t0 = now_ms();
	ret = poll_fd(rfd, POLLIN, LONG_MS, &revents);
	dt = now_ms() - t0;
	pthread_join(t, NULL);
	CHECK(ret > 0, "P6 chặn rồi đánh thức: poll trả > 0");
	CHECK(revents & POLLIN, "P6 chặn rồi đánh thức: có POLLIN");
	CHECK(dt >= SHORT_MS - TOL_MS && dt < LONG_MS,
	      "P6 đánh thức đúng lúc ghi (không phải timeout)");
out:
	close(rfd);
	close(wfd);
	drain();
}

/* P7: poll(POLLIN) đang chặn phải nhận POLLHUP khi thread đóng writer cuối */
static void test_p7_block_then_hup(void)
{
	int wfd, rfd, ret;
	short revents = 0;
	long long t0, dt;
	pthread_t t;
	struct job j;

	drain();
	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P7 mở thiết bị");
		return;
	}
	/* Thread sẽ đóng writer; sau đó main không đóng w nữa. */
	j.fd = wfd;
	j.delay_ms = SHORT_MS;
	j.op = OP_CLOSE;
	if (pthread_create(&t, NULL, job_run, &j) != 0) {
		CHECK(0, "P7 tạo thread");
		close(wfd);
		goto out;
	}
	t0 = now_ms();
	ret = poll_fd(rfd, POLLIN, LONG_MS, &revents);
	dt = now_ms() - t0;
	pthread_join(t, NULL);
	CHECK(ret > 0, "P7 đóng writer khi đang chặn: poll trả > 0");
	CHECK(revents & POLLHUP, "P7 đóng writer khi đang chặn: có POLLHUP");
	CHECK(dt >= SHORT_MS - TOL_MS && dt < LONG_MS,
	      "P7 được đánh thức đúng lúc đóng writer");
out:
	close(rfd);
	drain();
}

/* P8: còn dữ liệu nhưng hết writer, poll phải có POLLIN và không có POLLHUP */
static void test_p8_data_then_no_writer(void)
{
	int wfd, rfd, ret;
	short revents = 0;
	char buf[16];

	drain();
	if (open_pair(&wfd, &rfd) != 0) {
		CHECK(0, "P8 mở thiết bị");
		return;
	}
	if (write(wfd, "0123456789", 10) != 10) {
		CHECK(0, "P8 ghi 10 byte");
		goto out;
	}
	close(wfd);
	wfd = -1;
	ret = poll_fd(rfd, POLLIN | POLLHUP, 0, &revents);
	CHECK(ret == 1, "P8 còn dữ liệu, hết writer: poll trả 1");
	CHECK(revents & POLLIN, "P8 còn dữ liệu, hết writer: có POLLIN");
	CHECK(!(revents & POLLHUP), "P8 còn dữ liệu, hết writer: không có POLLHUP");
	CHECK(read(rfd, buf, 10) == 10, "P8 đọc lại đủ 10 byte");
out:
	if (wfd >= 0)
		close(wfd);
	close(rfd);
	drain();
}

/* Chạy tuần tự P1 đến P8, in số lỗi và trả mã thoát 0 hoặc 1 */
int main(void) 
{
	printf("== test_poll: sbpipe0 ==\n");
	test_p1_empty_timeout();
	test_p2_empty_writable();
	test_p3_data_readable();
	test_p4_full_not_writable();
	test_p5_block_then_writable();
	test_p6_block_then_readable();
	test_p7_block_then_hup();
	test_p8_data_then_no_writer();
	printf("failures=%d\n", failures);
	return failures ? 1 : 0;
}
