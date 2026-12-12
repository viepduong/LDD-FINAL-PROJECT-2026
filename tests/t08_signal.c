/*
 * T08: read/write đang ngủ mà nhận signal phải trả -ERESTARTSYS.
 * Người dùng thấy kết quả phụ thuộc cờ SA_RESTART của handler:
 *  - không có SA_RESTART: lời gọi trả -1/EINTR (tình huống a, c).
 *  - có SA_RESTART: lời gọi tự chạy lại và vẫn ngủ tiếp (tình huống b);
 *    đây là bằng chứng kernel trả -ERESTARTSYS chứ không phải -EINTR.
 * Dùng sigaction, không dùng signal() (glibc luôn bật SA_RESTART).
 */
#include "common.h"
#include <signal.h>
#include <string.h>

struct io_args {
	int fd;
	char buf[64];
};

static struct io_args ra, wa;
static struct thr t1, t2, t3;
static volatile sig_atomic_t hit;

static void on_usr1(int sig)
{
	(void)sig;
	hit = 1;
}

static void install_handler(int flags)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_usr1;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = flags;
	if (sigaction(SIGUSR1, &sa, NULL) != 0) {
		perror("sigaction");
		exit(2);
	}
}

static long reader_fn(void *p)
{
	struct io_args *args = p;

	return read(args->fd, args->buf, 16);
}

static long writer_fn(void *p)
{
	struct io_args *args = p;

	return write(args->fd, args->buf, 40);
}

int main(void)
{
	int rfd, wfd, cap, n, i, joined;
	ssize_t w;

	test_init("T08", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);
	cap = get_cap();

	ra.fd = rfd;
	wa.fd = wfd;
	for (i = 0; i < 40; i++)
		wa.buf[i] = pat(cap + i);

	/* (a) read ngủ trên buffer rỗng; handler không SA_RESTART -> EINTR. */
	install_handler(0);
	hit = 0;
	thr_start(&t1, reader_fn, &ra);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t1), "(a) rỗng, còn writer: read đang ngủ");
	pthread_kill(t1.tid, SIGUSR1);
	joined = thr_join_timeout(&t1, FINISH_MS);
	CHECK(joined == 0,
	      "(a) nhận signal: thread đọc thoát khỏi read trong vòng 5 s");
	/* Chưa join được thì t1.ret và t1.err chưa có giá trị thật. */
	if (joined != 0)
		return test_done();
	CHECK(t1.ret == -1, "(a) read bị signal ngắt: trả về -1");
	CHECK(t1.err == EINTR,
	      "(a) errno là EINTR (kernel trả -ERESTARTSYS, không có SA_RESTART)");
	CHECK(hit == 1, "(a) handler của signal đã chạy");

	/* (b) Cùng tình huống nhưng handler có SA_RESTART: read tự chạy lại. */
	install_handler(SA_RESTART);
	hit = 0;
	thr_start(&t2, reader_fn, &ra);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t2), "(b) rỗng, còn writer: read đang ngủ");
	pthread_kill(t2.tid, SIGUSR1);
	msleep(BLOCK_MS);
	CHECK(hit == 1, "(b) handler của signal đã chạy");
	CHECK(thr_is_blocked(&t2),
	      "(b) có SA_RESTART: read tự chạy lại và vẫn đang ngủ");
	w = write(wfd, "x", 1);
	CHECK(w == 1, "(b) ghi 1 byte để đánh thức reader");
	joined = thr_join_timeout(&t2, FINISH_MS);
	CHECK(joined == 0, "(b) có dữ liệu: thread đọc tỉnh dậy trong vòng 5 s");
	if (joined != 0)
		return test_done();
	CHECK(t2.ret == 1, "(b) read đã chạy lại và trả về 1 byte vừa ghi");

	/* (c) write ngủ trên buffer đầy; handler không SA_RESTART -> EINTR. */
	drain(0);
	install_handler(0);
	hit = 0;
	n = fill_to(wfd, cap);
	CHECK(n == cap, "chuẩn bị (c): buffer đã đầy đúng cap byte");
	/* Chuẩn bị sai thì các bước sau không còn ý nghĩa. */
	if (n != cap)
		return test_done();
	thr_start(&t3, writer_fn, &wa);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t3), "(c) đầy: write 40 byte đang ngủ");
	pthread_kill(t3.tid, SIGUSR1);
	joined = thr_join_timeout(&t3, FINISH_MS);
	CHECK(joined == 0,
	      "(c) nhận signal: thread ghi thoát khỏi write trong vòng 5 s");
	if (joined != 0)
		return test_done();
	CHECK(t3.ret == -1, "(c) write bị signal ngắt: trả về -1");
	CHECK(t3.err == EINTR,
	      "(c) errno là EINTR (kernel trả -ERESTARTSYS, không có SA_RESTART)");
	CHECK(hit == 1, "(c) handler của signal đã chạy");

	close(wfd);
	close(rfd);
	return test_done();
}
