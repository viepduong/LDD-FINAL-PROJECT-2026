/*
 * T10: poll() báo đúng trạng thái của thiết bị.
 *  - có dữ liệu -> POLLIN; còn chỗ trống (>= 1 byte) -> POLLOUT.
 *  - hết writer và buffer rỗng -> POLLHUP; còn dữ liệu -> chỉ POLLIN, chưa
 *    POLLHUP (thiết kế điểm 5: POLLHUP khi count == 0 và writers == 0).
 *  - poll() đang chờ phải được đánh thức khi có dữ liệu, khi có chỗ trống,
 *    hoặc khi writer cuối đóng.
 * Hỏi trạng thái tức thời bằng timeout 0; chờ bằng thread poll() timeout 8 s.
 */
#include "common.h"
#include <poll.h>

#define POLL_MS 8000

struct poll_args {
	int fd;
	short events;
	short revents;
};

static struct poll_args pa5, pa6, pa7;
static struct thr t5, t6, t7;

/* Hỏi trạng thái ngay (timeout 0), trả về revents. */
static int poll_now(int fd, short events)
{
	struct pollfd p;

	p.fd = fd;
	p.events = events;
	p.revents = 0;
	if (poll(&p, 1, 0) < 0) {
		perror("poll");
		exit(2);
	}
	return p.revents;
}

/* Thread chờ poll(); trả về giá trị của poll(), revents lưu vào tham số. */
static long poll_fn(void *p)
{
	struct poll_args *a = p;
	struct pollfd pf;
	int ret;

	pf.fd = a->fd;
	pf.events = a->events;
	pf.revents = 0;
	ret = poll(&pf, 1, POLL_MS);
	a->revents = pf.revents;
	return ret;
}

int main(void)
{
	char buf[64];
	int rfd, wfd, cap, n, ev, joined;
	ssize_t w, r;

	test_init("T10", 10);
	drain(0);
	rfd = open_dev(0, O_RDONLY);
	wfd = open_dev(0, O_WRONLY);
	cap = get_cap();

	/* P1: rỗng, còn writer. */
	ev = poll_now(rfd, POLLIN);
	CHECK((ev & POLLIN) == 0 && (ev & POLLHUP) == 0,
	      "P1 rỗng, còn writer: không báo POLLIN, không báo POLLHUP");
	ev = poll_now(wfd, POLLOUT);
	CHECK((ev & POLLOUT) != 0, "P1 rỗng: báo POLLOUT (còn chỗ ghi)");

	/* P2: có dữ liệu. */
	w = write(wfd, "ABC", 3);
	CHECK(w == 3, "chuẩn bị P2: ghi 3 byte");
	if (w != 3)
		return test_done();
	ev = poll_now(rfd, POLLIN);
	CHECK((ev & POLLIN) != 0, "P2 có dữ liệu: báo POLLIN");
	ev = poll_now(wfd, POLLOUT);
	CHECK((ev & POLLOUT) != 0, "P2 còn chỗ trống: vẫn báo POLLOUT");
	drain(0);

	/* P3: đầy. */
	n = fill_to(wfd, cap);
	CHECK(n == cap, "chuẩn bị P3: buffer đã đầy đúng cap byte");
	if (n != cap)
		return test_done();
	ev = poll_now(wfd, POLLOUT);
	CHECK((ev & POLLOUT) == 0, "P3 đầy: không báo POLLOUT");
	ev = poll_now(rfd, POLLIN);
	CHECK((ev & POLLIN) != 0, "P3 đầy: báo POLLIN");

	/* P4: đọc 1 byte, trống còn đúng 1 byte. */
	r = read(rfd, buf, 1);
	CHECK(r == 1, "chuẩn bị P4: đọc ra 1 byte, trống còn đúng 1 byte");
	ev = poll_now(wfd, POLLOUT);
	CHECK((ev & POLLOUT) != 0, "P4 còn 1 byte trống: báo POLLOUT");
	drain(0);

	/* P5: poll(POLLIN) đang chờ trên buffer rỗng, ghi 1 byte thì tỉnh. */
	pa5.fd = rfd;
	pa5.events = POLLIN;
	thr_start(&t5, poll_fn, &pa5);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t5), "P5 rỗng, còn writer: poll(POLLIN) đang chờ");
	w = write(wfd, "x", 1);
	CHECK(w == 1, "P5 ghi 1 byte để đánh thức poll");
	joined = thr_join_timeout(&t5, FINISH_MS);
	CHECK(joined == 0, "P5 có dữ liệu: poll tỉnh dậy trong vòng 5 s");
	/* Chưa join được thì t5.ret và pa5.revents chưa có giá trị thật. */
	if (joined != 0)
		return test_done();
	CHECK(t5.ret == 1 && (pa5.revents & POLLIN) != 0,
	      "P5 poll trả về 1 và báo POLLIN");
	drain(0);

	/* P6: poll(POLLOUT) đang chờ khi đầy, đọc 1 byte thì tỉnh. */
	n = fill_to(wfd, cap);
	CHECK(n == cap, "chuẩn bị P6: buffer đã đầy đúng cap byte");
	if (n != cap)
		return test_done();
	pa6.fd = wfd;
	pa6.events = POLLOUT;
	thr_start(&t6, poll_fn, &pa6);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t6), "P6 đầy: poll(POLLOUT) đang chờ");
	r = read(rfd, buf, 1);
	CHECK(r == 1, "P6 đọc ra 1 byte để giải phóng chỗ");
	joined = thr_join_timeout(&t6, FINISH_MS);
	CHECK(joined == 0, "P6 có chỗ trống: poll tỉnh dậy trong vòng 5 s");
	if (joined != 0)
		return test_done();
	CHECK(t6.ret == 1 && (pa6.revents & POLLOUT) != 0,
	      "P6 poll trả về 1 và báo POLLOUT");
	drain(0);

	/* P7: poll(POLLIN) đang chờ, writer cuối đóng thì tỉnh với POLLHUP. */
	pa7.fd = rfd;
	pa7.events = POLLIN;
	thr_start(&t7, poll_fn, &pa7);
	msleep(BLOCK_MS);
	CHECK(thr_is_blocked(&t7), "P7 rỗng, còn writer: poll(POLLIN) đang chờ");
	close(wfd);
	joined = thr_join_timeout(&t7, FINISH_MS);
	CHECK(joined == 0, "P7 writer cuối đóng: poll tỉnh dậy trong vòng 5 s");
	if (joined != 0)
		return test_done();
	CHECK(t7.ret == 1 && (pa7.revents & POLLHUP) != 0,
	      "P7 poll trả về 1 và báo POLLHUP");

	/* P8: hết writer: rỗng, còn dữ liệu, rồi đọc hết. */
	ev = poll_now(rfd, POLLIN);
	CHECK((ev & POLLHUP) != 0 && (ev & POLLIN) == 0,
	      "P8 rỗng, hết writer: báo POLLHUP, không báo POLLIN");
	wfd = open_dev(0, O_WRONLY);
	w = write(wfd, "ABC", 3);
	close(wfd);
	CHECK(w == 3, "chuẩn bị P8: ghi 3 byte rồi đóng writer cuối");
	if (w != 3)
		return test_done();
	ev = poll_now(rfd, POLLIN);
	CHECK((ev & POLLIN) != 0 && (ev & POLLHUP) == 0,
	      "P8 còn dữ liệu, hết writer: báo POLLIN, chưa báo POLLHUP");
	r = read(rfd, buf, sizeof(buf));
	CHECK(r == 3, "P8 đọc ra 3 byte còn lại");
	ev = poll_now(rfd, POLLIN);
	CHECK((ev & POLLHUP) != 0 && (ev & POLLIN) == 0,
	      "P8 đã đọc hết, hết writer: chỉ còn POLLHUP");

	close(rfd);
	return test_done();
}
