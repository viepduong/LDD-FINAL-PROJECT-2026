/*
 * S1: stress 4 writer + 4 reader trên /dev/sbpipe0, tối thiểu 60 s.
 *
 * Mỗi bản ghi dài 64 byte: magic, id writer, số thứ tự (seq), 44 byte mẫu
 * tính từ (id, seq) và checksum FNV-1a. Writer ghi bản ghi nguyên khối
 * (blocking, write 64 byte phải trả đúng 64). Reader đọc từng 64 byte, kiểm
 * định dạng và checksum, đánh dấu (writer, seq) vào bitmap dùng chung.
 *
 * Kiểm: không treo, không bản ghi bị cắt/trộn/sai checksum, không bị đọc hai
 * lần, không bị mất, tổng đọc bằng tổng ghi, mỗi reader thấy seq của từng
 * writer tăng dần.
 *
 * Mở MỌI fd ghi trước khi reader chạy (tránh reader gặp EOF sớm). Khi hết
 * giờ, writer đóng fd; reader đọc nốt rồi nhận EOF (read trả 0) và thoát.
 *
 * Biến môi trường STRESS_SECONDS (mặc định 60) rút ngắn thời gian khi phát
 * triển; bản chạy chính thức dùng 60 s.
 */
#include "common.h"
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NW		4
#define NR		4
#define MAXSEQ		(1u << 24)
#define MAGIC		0x53425031u	/* "SBP1" */
#define JOIN_MS		20000

struct rec {
	uint32_t magic;
	uint32_t wid;
	uint64_t seq;
	uint8_t pat[44];
	uint32_t sum;
} __attribute__((packed));

_Static_assert(sizeof(struct rec) == 64, "bản ghi phải dài đúng 64 byte");

struct wctx {
	int id;
	int fd;
	uint64_t n;		/* số bản ghi đã ghi thành công */
	unsigned long long err;
};

struct rctx {
	int fd;
	uint64_t ok;		/* số bản ghi đọc đúng */
	unsigned long long badfmt, dup, ooo, badlen;
	int has[NW];
	uint64_t last[NW];
};

static uint8_t seen[NW][MAXSEQ / 8];	/* bitmap (writer, seq) đã được đọc */
static volatile int stop;

static uint32_t fnv1a(const uint8_t *p, size_t n)
{
	uint32_t h = 2166136261u;
	size_t i;

	for (i = 0; i < n; i++) {
		h ^= p[i];
		h *= 16777619u;
	}
	return h;
}

static void fill_rec(struct rec *r, uint32_t wid, uint64_t seq)
{
	size_t j;

	r->magic = MAGIC;
	r->wid = wid;
	r->seq = seq;
	for (j = 0; j < sizeof(r->pat); j++)
		r->pat[j] = (uint8_t)(wid * 31 + seq * 7 + j * 13);
	r->sum = fnv1a((const uint8_t *)r, offsetof(struct rec, sum));
}

static int rec_ok(const struct rec *r)
{
	size_t j;

	if (r->magic != MAGIC || r->wid >= NW || r->seq >= MAXSEQ)
		return 0;
	for (j = 0; j < sizeof(r->pat); j++)
		if (r->pat[j] != (uint8_t)(r->wid * 31 + r->seq * 7 + j * 13))
			return 0;
	return r->sum == fnv1a((const uint8_t *)r, offsetof(struct rec, sum));
}

static long remain_ms(long deadline)	/* thời gian còn lại tới hạn chung, tối thiểu 1 ms */
{
	long d = deadline - (long)now_ms();

	return d > 1 ? d : 1;
}

static long writer_fn(void *p)
{
	struct wctx *c = p;
	struct rec r;
	ssize_t w;

	while (!__atomic_load_n(&stop, __ATOMIC_RELAXED) && c->n < MAXSEQ) {
		fill_rec(&r, (uint32_t)c->id, c->n);
		w = write(c->fd, &r, sizeof(r));
		if (w == (ssize_t)sizeof(r)) {
			c->n++;
		} else {
			c->err++;
			break;
		}
	}
	close(c->fd);
	return 0;
}

static long reader_fn(void *p)
{
	struct rctx *c = p;
	struct rec r;
	uint8_t mask, old;
	ssize_t k;
	int w;

	for (;;) {
		k = read(c->fd, &r, sizeof(r));
		if (k == 0)
			break;		/* EOF: hết dữ liệu và hết writer */
		if (k != (ssize_t)sizeof(r)) {
			c->badlen++;
			break;
		}
		if (!rec_ok(&r)) {
			c->badfmt++;
			continue;
		}
		w = (int)r.wid;
		mask = (uint8_t)(1u << (r.seq & 7));
		old = __atomic_fetch_or(&seen[w][r.seq >> 3], mask, __ATOMIC_RELAXED);
		if (old & mask)
			c->dup++;
		if (c->has[w] && r.seq <= c->last[w])
			c->ooo++;
		c->has[w] = 1;
		c->last[w] = r.seq;
		c->ok++;
	}
	close(c->fd);
	return 0;
}

int main(void)
{
	struct thr tw[NW], tr[NR];
	struct wctx wc[NW];
	struct rctx rc[NR];
	uint64_t total_w = 0, total_r = 0, lost = 0, s;
	unsigned long long badfmt = 0, dup = 0, ooo = 0, badlen = 0, werr = 0;
	int secs = 60, i, hung_w = 0, hung_r = 0, all_w = 1, fd;
	long t0, elapsed, tick = 0, deadline;
	const char *env;
	char c;

	env = getenv("STRESS_SECONDS");
	if (env && atoi(env) > 0)
		secs = atoi(env);
	test_init("S1", secs + 240);
	drain(0);

	memset(wc, 0, sizeof(wc));
	memset(rc, 0, sizeof(rc));
	for (i = 0; i < NW; i++) {	/* mở MỌI fd ghi trước, rồi mới mở fd đọc */
		wc[i].id = i;
		wc[i].fd = open_dev(0, O_WRONLY);
	}
	for (i = 0; i < NR; i++)
		rc[i].fd = open_dev(0, O_RDONLY);

	printf("S1: %d writer + %d reader, chạy %d s\n", NW, NR, secs);
	fflush(stdout);
	for (i = 0; i < NR; i++)
		thr_start(&tr[i], reader_fn, &rc[i]);
	for (i = 0; i < NW; i++)
		thr_start(&tw[i], writer_fn, &wc[i]);

	t0 = (long)now_ms();
	while ((elapsed = (long)now_ms() - t0) < secs * 1000L) {
		if (elapsed / 10000 > tick) {
			tick = elapsed / 10000;
			printf("S1: đã chạy %ld s / %d s\n", elapsed / 1000, secs);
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
		total_w += wc[i].n;
		werr += wc[i].err;
		if (wc[i].n == 0)
			all_w = 0;
		for (s = 0; s < wc[i].n; s++)
			if (!(seen[i][s >> 3] & (1u << (s & 7))))
				lost++;
	}
	for (i = 0; i < NR; i++) {
		total_r += rc[i].ok;
		badfmt += rc[i].badfmt;
		dup += rc[i].dup;
		ooo += rc[i].ooo;
		badlen += rc[i].badlen;
	}

	printf("S1: thực tế %ld ms; ghi %llu, đọc %llu bản ghi (%llu bản ghi/s)\n",
	       elapsed, (unsigned long long)total_w, (unsigned long long)total_r,
	       (unsigned long long)(total_r * 1000 / (elapsed > 0 ? elapsed : 1)));
	for (i = 0; i < NW; i++)
		printf("S1: writer %d ghi %llu bản ghi\n", i, (unsigned long long)wc[i].n);
	for (i = 0; i < NR; i++)
		printf("S1: reader %d đọc %llu bản ghi\n", i, (unsigned long long)rc[i].ok);
	printf("S1: lỗi: sai định dạng/checksum=%llu, đọc hai lần=%llu, mất=%llu\n",
	       badfmt, dup, (unsigned long long)lost);
	printf("S1: lỗi: sai thứ tự=%llu, read lệch độ dài=%llu, write lỗi=%llu\n",
	       ooo, badlen, werr);
	fflush(stdout);

	CHECK(hung_w == 0, "mọi writer kết thúc đúng hạn, không treo");
	CHECK(hung_r == 0, "mọi reader kết thúc đúng hạn (nhận EOF), không treo");
	CHECK(werr == 0, "mọi lần write 64 byte đều trả đúng 64 (nguyên khối)");
	CHECK(badlen == 0, "mọi lần read đều trả đúng 64 byte (không bản ghi bị cắt)");
	CHECK(badfmt == 0, "không bản ghi nào sai định dạng hoặc sai checksum");
	CHECK(dup == 0, "không bản ghi nào bị đọc hai lần");
	CHECK(lost == 0, "không bản ghi nào bị mất (mọi cặp writer, seq đều được đọc)");
	CHECK(total_r == total_w, "tổng số bản ghi đọc bằng tổng số bản ghi ghi");
	CHECK(ooo == 0, "mỗi reader thấy seq của từng writer tăng dần");
	CHECK(all_w && total_r > 0, "cả 4 writer đều ghi được dữ liệu và reader đọc được dữ liệu");

	if (hung_w == 0 && hung_r == 0) {
		fd = open_dev(0, O_RDONLY | O_NONBLOCK);
		CHECK(read(fd, &c, 1) == 0,
		      "sau khi kết thúc: thiết bị rỗng và hết writer (read trả 0)");
		close(fd);
	} else {
		CHECK(0, "sau khi kết thúc: không kiểm được thiết bị vì còn thread treo");
	}

	return test_done();
}
