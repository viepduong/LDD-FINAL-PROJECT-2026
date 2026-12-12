/*
 * S2: stress với kích thước thay đổi 1-300 byte, 4 writer + 4 reader.
 *
 * Writer ghi các khối có kích thước ngẫu nhiên 1..300 byte (gồm cả khối
 * <= 64 byte nguyên khối và khối > 64 byte có thể bị ghi một phần; writer
 * ghi tiếp phần còn lại) với nội dung ngẫu nhiên. Reader đọc với kích thước
 * ngẫu nhiên 1..300. Mỗi bên đếm tổng số byte và histogram 256 giá trị byte
 * của dữ liệu đã ghi/đã đọc. Dữ liệu từ nhiều writer trộn lẫn nên không
 * kiểm được thứ tự; oracle là tổng số byte và histogram phải khớp.
 *
 * Chạy trên /dev/sbpipe1 (S1 chạy trên /dev/sbpipe0). Mở MỌI fd ghi trước
 * khi reader chạy. Biến môi trường S2_SECONDS (mặc định 30) chỉnh thời gian.
 */
#include "common.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NW		4
#define NR		4
#define MAXSZ		300
#define JOIN_MS		20000

struct wctx {
	int id;
	int fd;
	uint64_t total;
	uint64_t hist[256];
	unsigned long long err, partial;
	size_t smin, smax;
};

struct rctx {
	int id;
	int fd;
	uint64_t total;
	uint64_t hist[256];
	unsigned long long err;
};

static volatile int stop;

static uint64_t rnd(uint64_t *s)	/* xorshift64 */
{
	uint64_t x = *s;

	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	*s = x;
	return x;
}

static long remain_ms(long deadline)	/* thời gian còn lại tới hạn chung, tối thiểu 1 ms */
{
	long d = deadline - (long)now_ms();

	return d > 1 ? d : 1;
}

static long writer_fn(void *p)
{
	struct wctx *c = p;
	uint64_t seed = 0x9E3779B97F4A7C15ull * (uint64_t)(c->id + 1);
	unsigned char buf[MAXSZ];
	size_t s, off, i;
	ssize_t k;

	c->smin = MAXSZ + 1;
	while (!__atomic_load_n(&stop, __ATOMIC_RELAXED)) {
		s = 1 + rnd(&seed) % MAXSZ;
		for (i = 0; i < s; i++)
			buf[i] = (unsigned char)(rnd(&seed) >> 24);
		off = 0;
		while (off < s) {
			k = write(c->fd, buf + off, s - off);
			if (k <= 0 || (size_t)k > s - off) {
				c->err++;
				goto out;
			}
			if ((size_t)k < s - off)
				c->partial++;
			off += (size_t)k;
		}
		for (i = 0; i < s; i++)
			c->hist[buf[i]]++;
		c->total += s;
		if (s < c->smin)
			c->smin = s;
		if (s > c->smax)
			c->smax = s;
	}
out:
	close(c->fd);
	return 0;
}

static long reader_fn(void *p)
{
	struct rctx *c = p;
	uint64_t seed = 0xD1B54A32D192ED03ull * (uint64_t)(c->id + 1);
	unsigned char buf[MAXSZ];
	size_t want, i;
	ssize_t k;

	for (;;) {
		want = 1 + rnd(&seed) % MAXSZ;
		k = read(c->fd, buf, want);
		if (k == 0)
			break;		/* EOF: hết dữ liệu và hết writer */
		if (k < 0 || (size_t)k > want) {
			c->err++;
			break;
		}
		for (i = 0; i < (size_t)k; i++)
			c->hist[buf[i]]++;
		c->total += (size_t)k;
	}
	close(c->fd);
	return 0;
}

int main(void)
{
	struct thr tw[NW], tr[NR];
	struct wctx wc[NW];
	struct rctx rc[NR];
	uint64_t total_w = 0, total_r = 0, hw[256], hr[256];
	unsigned long long werr = 0, rerr = 0, partial = 0;
	size_t smin = MAXSZ + 1, smax = 0;
	int secs = 30, i, v, mismatch = 0, hung_w = 0, hung_r = 0, all_w = 1, fd;
	long t0, elapsed, tick = 0, deadline;
	const char *env;
	char c;

	env = getenv("S2_SECONDS");
	if (env && atoi(env) > 0)
		secs = atoi(env);
	test_init("S2", secs + 120);
	drain(1);

	memset(wc, 0, sizeof(wc));
	memset(rc, 0, sizeof(rc));
	memset(hw, 0, sizeof(hw));
	memset(hr, 0, sizeof(hr));
	for (i = 0; i < NW; i++) {	/* mở MỌI fd ghi trước, rồi mới mở fd đọc */
		wc[i].id = i;
		wc[i].fd = open_dev(1, O_WRONLY);
	}
	for (i = 0; i < NR; i++) {
		rc[i].id = i;
		rc[i].fd = open_dev(1, O_RDONLY);
	}

	printf("S2: %d writer + %d reader trên sbpipe1, chạy %d s\n", NW, NR, secs);
	fflush(stdout);
	for (i = 0; i < NR; i++)
		thr_start(&tr[i], reader_fn, &rc[i]);
	for (i = 0; i < NW; i++)
		thr_start(&tw[i], writer_fn, &wc[i]);

	t0 = (long)now_ms();
	while ((elapsed = (long)now_ms() - t0) < secs * 1000L) {
		if (elapsed / 10000 > tick) {
			tick = elapsed / 10000;
			printf("S2: đã chạy %ld s / %d s\n", elapsed / 1000, secs);
			fflush(stdout);
		}
		msleep(200);
	}
	__atomic_store_n(&stop, 1, __ATOMIC_RELAXED);

	deadline = (long)now_ms() + JOIN_MS;
	for (i = 0; i < NW; i++)
		if (thr_join_timeout(&tw[i], remain_ms(deadline)) != 0)
			hung_w++;
	for (i = 0; i < NR; i++)
		if (thr_join_timeout(&tr[i], remain_ms(deadline)) != 0)
			hung_r++;
	elapsed = (long)now_ms() - t0;

	for (i = 0; i < NW; i++) {
		total_w += wc[i].total;
		werr += wc[i].err;
		partial += wc[i].partial;
		if (wc[i].total == 0)
			all_w = 0;
		if (wc[i].smin < smin)
			smin = wc[i].smin;
		if (wc[i].smax > smax)
			smax = wc[i].smax;
		for (v = 0; v < 256; v++)
			hw[v] += wc[i].hist[v];
	}
	for (i = 0; i < NR; i++) {
		total_r += rc[i].total;
		rerr += rc[i].err;
		for (v = 0; v < 256; v++)
			hr[v] += rc[i].hist[v];
	}
	for (v = 0; v < 256; v++)
		if (hw[v] != hr[v])
			mismatch++;

	printf("S2: thực tế %ld ms; ghi %llu byte, đọc %llu byte\n",
	       elapsed, (unsigned long long)total_w, (unsigned long long)total_r);
	for (i = 0; i < NW; i++)
		printf("S2: writer %d ghi %llu byte\n", i, (unsigned long long)wc[i].total);
	for (i = 0; i < NR; i++)
		printf("S2: reader %d đọc %llu byte\n", i, (unsigned long long)rc[i].total);
	printf("S2: số lần write bị ghi một phần: %llu\n", partial);
	printf("S2: kích thước write nhỏ nhất %zu, lớn nhất %zu\n", smin, smax);
	printf("S2: lỗi write=%llu, lỗi read=%llu\n", werr, rerr);
	printf("S2: số giá trị byte (trong 256) có histogram lệch: %d\n", mismatch);
	fflush(stdout);

	CHECK(hung_w == 0, "mọi writer kết thúc đúng hạn, không treo");
	CHECK(hung_r == 0, "mọi reader kết thúc đúng hạn (nhận EOF), không treo");
	CHECK(werr == 0, "mọi lần write trả số byte hợp lệ (1 tới số còn lại)");
	CHECK(rerr == 0, "mọi lần read trả số byte hợp lệ (không âm, không quá yêu cầu)");
	CHECK(total_r == total_w, "tổng số byte đọc bằng tổng số byte ghi");
	CHECK(mismatch == 0, "histogram 256 giá trị byte của dữ liệu đọc khớp dữ liệu ghi");
	CHECK(smin == 1 && smax == MAXSZ, "kích thước write phủ từ 1 đến 300 byte");
	CHECK(all_w && total_w > 0, "cả 4 writer đều ghi được dữ liệu");

	if (hung_w == 0 && hung_r == 0) {
		fd = open_dev(1, O_RDONLY | O_NONBLOCK);
		CHECK(read(fd, &c, 1) == 0,
		      "sau khi kết thúc: thiết bị rỗng và hết writer (read trả 0)");
		close(fd);
	} else {
		CHECK(0, "sau khi kết thúc: không kiểm được thiết bị vì còn thread treo");
	}

	return test_done();
}
