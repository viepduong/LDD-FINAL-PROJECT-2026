#ifndef COMMON_H
#define COMMON_H
#define _GNU_SOURCE
#include <stdio.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

#define CAP 4096
#define BLOCK_MS 300
#define FINISH_MS 5000

static int failures = 0;

/* Kiểm tra một điều kiện: in PASS hoặc FAIL (kèm tên file, số dòng) và đếm số lần thất bại. */
#define CHECK(cond, name) do { \
	if (cond) { \
		printf("PASS: %s\n", name); \
	} else { \
		failures++; \
		printf("FAIL: %s (%s:%d)\n", name, __FILE__, __LINE__); \
	} \
} while (0)

/* Đọc dung lượng ring buffer hiện tại của driver từ /sys, mặc định 4096 nếu không đọc được. */
static inline size_t get_cap(void)
{
	size_t capacity = 4096;
	FILE *f = fopen("/sys/module/sbpipe/parameters/capacity", "r");
	if (f) {
		if (fscanf(f, "%zu", &capacity) != 1)
			capacity = 4096;
		fclose(f);
	}

	return capacity;
}

/* Mở /dev/sbpipe<n> với cờ cho trước, in lỗi và thoát (mã 2) nếu mở thất bại. */
static inline int open_dev(int n, int flags)
{
	char path[64];
	int fd;

	snprintf(path, sizeof(path), "/dev/sbpipe%d", n);
	fd = open(path, flags);
	if (fd < 0) {
		perror(path);
		exit(2);
	}
	return fd;
}

/* Xả sạch dữ liệu còn trong thiết bị n để test bắt đầu từ trạng thái rỗng. */
static inline void drain(int n)
{
	char buf[64];
	int fd = open_dev(n, O_RDONLY | O_NONBLOCK);
	while (read(fd, buf, 64) > 0) {}
	close(fd);
}

/* Ngủ đúng ms mili-giây, tự ngủ tiếp phần còn lại nếu bị signal ngắt. */
static inline void msleep(int ms)
{
	struct timespec ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec= (long)(ms % 1000) * 1000000;
	while (nanosleep(&ts, &ts) && errno == EINTR) {}
}

/* Bật (on = 1) hoặc tắt (on = 0) cờ O_NONBLOCK của fd. */
static inline void set_nonblock(int fd, int on)
{
	int flags = fcntl(fd, F_GETFL);
	if (flags == -1) {
		perror("F_GETFL fail\n");
		exit(2);
	}

	if (on)
		flags |= O_NONBLOCK;
	else
		flags &= ~O_NONBLOCK;

	if (fcntl(fd, F_SETFL, flags) == -1) {
		perror("F_SETFL fail\n");
		exit(2);
	}
}

/* Trả về byte mẫu tại vị trí i của luồng dữ liệu (chu kỳ A..Z). */
static inline char pat(size_t i)
{
	return 'A' + (i % 26);
}

/* Kiểm tra n byte trong buf có khớp mẫu bắt đầu từ vị trí start hay không (1 = khớp). */
static inline int verify_pat(const char *buf, size_t n, size_t start)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (buf[i] != pat(start + i))
			return 0;
	return 1;
}

/* Ghi tối đa n byte theo mẫu vào fd (không bị chặn), trả về số byte thật sự ghi được. */
static inline int fill_to(int fd,size_t n)
{
	size_t total = 0;
	char buf[256];
	int old_flags;
	size_t k;

	old_flags = fcntl(fd, F_GETFL);
	if (old_flags == -1)
	{
		perror("F_GETFL fail"); exit(2);
	}

	set_nonblock(fd, 1);
	while (total < n) {
		size_t want = (n - total < sizeof(buf)) ? n - total : sizeof(buf);
		for (k = 0; k < want; k++)
			buf[k] = pat(total + k);

		k = 0;
		ssize_t r = write(fd, buf, want);
		if (r < 0) {
			if (errno == EAGAIN)
				break;          /* hết chỗ: dừng, không phải lỗi */
			perror("write"); exit(2);
		}
		total += r;
	}

	if (fcntl(fd, F_SETFL, old_flags) == -1) {
		perror("F_SETFL fail\n");
		exit(2);
	}

	return total;
}

/* Phiếu giao việc và báo cáo dùng chung giữa luồng chính và thread phụ. */
struct thr {
	pthread_t tid;
	long (*fn)(void *);
	void *arg;
	int started, done;
	long ret;
	int err;
};

/* Hàm chạy trong thread phụ: gọi việc thật rồi ghi lại kết quả, errno và cờ hoàn thành. */
static void *thr_main(void *p)
{
	struct thr *t = p;

	__atomic_store_n(&t->started, 1, __ATOMIC_SEQ_CST);
	t->ret = t->fn(t->arg);
	t->err = errno;
	__atomic_store_n(&t->done, 1, __ATOMIC_SEQ_CST);
	return NULL;
}

/* Tạo thread phụ chạy fn(arg), thoát (mã 2) nếu không tạo được. */
static inline void thr_start(struct thr *t, long (*fn)(void *), void *arg)
{
	int rc;

	t->fn = fn;
	t->arg = arg;
	t->started = 0;
	t->done = 0;
	t->ret = 0;
	t->err = 0;

	rc = pthread_create(&t->tid, NULL, thr_main, t);
	if (rc != 0) {
		fprintf(stderr, "pthread_create: %s\n", strerror(rc));
		exit(2);
	}
}

/* Trả 1 nếu thread đã bắt đầu nhưng chưa xong (đang bị chặn), ngược lại trả 0. */
static inline int thr_is_blocked(struct thr *t)
{
	return __atomic_load_n(&t->started, __ATOMIC_SEQ_CST) &&
	       !__atomic_load_n(&t->done, __ATOMIC_SEQ_CST);
}

/* Đợi thread kết thúc tối đa ms mili-giây: trả 0 nếu xong, -1 nếu quá hạn. */
static inline int thr_join_timeout(struct thr *t, int ms)
{
	struct timespec ts;
	int rc;

	clock_gettime(CLOCK_REALTIME, &ts);
	ts.tv_sec += ms / 1000;
	ts.tv_nsec += (long)(ms % 1000) * 1000000L;
	if (ts.tv_nsec >= 1000000000L) {
		ts.tv_sec++;
		ts.tv_nsec -= 1000000000L;
	}

	rc = pthread_timedjoin_np(t->tid, NULL, &ts);
	if (rc == 0)
		return 0;
	if (rc != ETIMEDOUT) {          /* lỗi thật, không phải quá hạn */
		fprintf(stderr, "pthread_timedjoin_np: %s\n", strerror(rc));
		exit(2);
	}
	return -1;                      /* quá hạn: thread vẫn đang chạy */
}

/* Bắt đầu test: tắt đệm stdout, in tên test và đặt đồng hồ tự kết thúc sau timeout_s giây. */
static inline void test_init(const char *name, int timeout_s)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("running test: %s\n", name);
	alarm(timeout_s);
}

/* Kết thúc test: in số lần thất bại và trả mã thoát (0 = đạt, 1 = có lỗi). */
static inline int test_done(void)
{
	printf("failures=%d\n", failures);
	return failures ? 1 : 0;
}

/* Trả về thời gian hiện tại tính bằng mili-giây (đồng hồ đơn điệu, không bị đổi giờ). */
static inline long long now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + (long long)ts.tv_nsec / 1000000;
}

#endif
