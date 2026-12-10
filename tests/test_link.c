// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// AX.25 connected mode (src/pkt/ax25_link.c): two links over a simulated channel (frames delayed, optionally lost
// at random), with a digipeater in the path for one test. Data each way must arrive whole and in order.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ax25_link.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rnd_state = 12345;
static uint32_t rnd(void)
{
	rnd_state = rnd_state * 1103515245u + 12345u;
	return rnd_state >> 8;
}

// ---- the channel ----
#define QMAX 256
typedef struct {
	uint8_t f[AX25_LINK_FRAME_MAX];
	size_t n;
	uint32_t at;	// delivered at
	int to;		// 0: A, 1: B, 2: the digipeater
} pkt_t;
static pkt_t q[QMAX];
static int qn;
static unsigned loss_pct;
static bool digi_in_path;
static uint32_t now;

typedef struct {
	ax25_link_t l;
	uint8_t got[16384];
	size_t got_n;
	int ev[16];
	int nev;
	int who;
	uint32_t frames_out;
	uint32_t busy_until;	// its transmitter is sending until then
} station_t;
static station_t A, B;

static void enqueue(const uint8_t *f, size_t n, int to, uint32_t delay)
{
	if (qn >= QMAX)
		return;
	memcpy(q[qn].f, f, n);
	q[qn].n = n;
	q[qn].at = now + delay;
	q[qn].to = to;
	qn++;
}

static bool trace;
static void send_cb(const uint8_t *f, size_t n, void *ctx)
{
	station_t *s = ctx;
	s->frames_out++;
	if (trace) {
		size_t al = 14;
		while (al < n && !(f[al - 1] & 1u))
			al += 7;
		uint8_t c = f[al];
		printf("%6u %c ctl=%02X ", now, s->who ? 'B' : 'A', c);
		if (!(c & 1)) printf("I ns=%u nr=%u p=%u len=%zu\n", (c >> 1) & 7, c >> 5, (c >> 4) & 1, n - al - 2);
		else if ((c & 3) == 1) printf("S %s nr=%u pf=%u %s\n", (c & 0xC) == 0 ? "RR" : (c & 0xC) == 4 ? "RNR" : "REJ", c >> 5, (c >> 4) & 1, (f[6] & 0x80) ? "cmd" : "rsp");
		else printf("U\n");
	}
	if (loss_pct && rnd() % 100u < loss_pct)
		return;
	// 9600 bit/s: a sender's frames go out one after another (100 ms of preamble before the first of a burst), so
	// they arrive in order, each when its last bit is in
	if ((int32_t)(s->busy_until - now) < 0)
		s->busy_until = now + 100u;
	s->busy_until += (uint32_t)(n * 8u * 1000u / 9600u) + 1u;
	enqueue(f, n, digi_in_path ? 2 : (s->who == 0 ? 1 : 0), s->busy_until - now);
}

static void deliver_cb(const uint8_t *d, size_t n, void *ctx)
{
	station_t *s = ctx;
	if (s->got_n + n <= sizeof s->got) {
		memcpy(s->got + s->got_n, d, n);
		s->got_n += n;
	}
}

static void event_cb(ax25_event_t ev, void *ctx)
{
	station_t *s = ctx;
	if (s->nev < 16)
		s->ev[s->nev++] = (int)ev;
}

static const ax25_link_ops_t ops = { send_cb, deliver_cb, event_cb };

// A digipeater (DIGI-1): repeats a frame whose next unrepeated digipeater it is, setting its H bit
static void digipeat(pkt_t *p)
{
	for (size_t k = 2; (k + 1) * 7 <= p->n; k++) {
		uint8_t *a = p->f + k * 7;
		if (a[6] & 0x80u) {
			if (a[6] & 1u)
				break;
			continue;
		}
		ax25l_addr_t me = { "DIGI", 1 }, here;
		size_t m = 0;
		for (int i = 0; i < 6; i++) {
			char c = (char)(a[i] >> 1);
			if (c != ' ')
				here.call[m++] = c;
		}
		here.call[m] = 0;
		here.ssid = (uint8_t)((a[6] >> 1) & 15u);
		if (strcmp(here.call, me.call) != 0 || here.ssid != me.ssid)
			return;
		a[6] |= 0x80u;
		// Who it goes to: the destination address's station
		char dst[7];
		m = 0;
		for (int i = 0; i < 6; i++) {
			char c = (char)(p->f[i] >> 1);
			if (c != ' ')
				dst[m++] = c;
		}
		dst[m] = 0;
		int to = strcmp(dst, A.l.me.call) == 0 ? 0 : 1;
		static uint32_t digi_busy;
		if (loss_pct && rnd() % 100u < loss_pct)
			return;
		if ((int32_t)(digi_busy - now) < 0)
			digi_busy = now + 100u;
		digi_busy += (uint32_t)(p->n * 8u * 1000u / 9600u) + 1u;
		enqueue(p->f, p->n, to, digi_busy - now);
		return;
	}
}

// Run for ms milliseconds of simulated time
static void run(uint32_t ms)
{
	uint32_t end = now + ms;
	while ((int32_t)(now - end) < 0) {
		now += 10;
		for (int i = 0; i < qn;) {
			if ((int32_t)(now - q[i].at) >= 0) {
				pkt_t p = q[i];
				memmove(&q[i], &q[i + 1], (size_t)(qn - i - 1) * sizeof(pkt_t));
				qn--;
				if (p.to == 2)
					digipeat(&p);
				else
					ax25_link_rx(p.to == 0 ? &A.l : &B.l, p.f, p.n, now);
			} else {
				i++;
			}
		}
		ax25_link_tick(&A.l, now);
		ax25_link_tick(&B.l, now);
	}
}

static void setup(void)
{
	memset(&A, 0, sizeof A);
	memset(&B, 0, sizeof B);
	qn = 0;
	A.who = 0;
	B.who = 1;
	ax25_link_init(&A.l, &ops, &A, "G0ABC", 7);
	ax25_link_init(&B.l, &ops, &B, "GB7PKT", 0);
	B.l.accept = true;
}

static void fill(uint8_t *buf, size_t n, uint8_t seed)
{
	for (size_t i = 0; i < n; i++)
		buf[i] = (uint8_t)(seed + i * 7u + (i >> 8));
}

// Both ways at once, in chunks as the send ring takes them
static void transfer(size_t na, size_t nb, uint32_t limit_ms, const char *what)
{
	static uint8_t da[8192], db[8192];
	fill(da, na, 1);
	fill(db, nb, 99);
	size_t sa = 0, sb = 0;
	uint32_t end = now + limit_ms;
	while ((sa < na || sb < nb || !ax25_link_idle(&A.l) || !ax25_link_idle(&B.l)) && (int32_t)(now - end) < 0) {
		size_t k = na - sa < 300 ? na - sa : 300;
		if (k && ax25_link_send(&A.l, da + sa, k, now))
			sa += k;
		k = nb - sb < 300 ? nb - sb : 300;
		if (k && ax25_link_send(&B.l, db + sb, k, now))
			sb += k;
		run(50);
	}
	run(2000);	// the last acknowledgements
	CHECK(B.got_n == na && memcmp(B.got, da, na) == 0, "%s: A -> B %zu of %zu bytes, in order", what, B.got_n, na);
	CHECK(A.got_n == nb && memcmp(A.got, db, nb) == 0, "%s: B -> A %zu of %zu bytes, in order", what, A.got_n, nb);
}

static void test_addr(void)
{
	ax25l_addr_t a;
	char t[10];
	CHECK(ax25l_addr_parse("gb7pkt-12", &a) && strcmp(a.call, "GB7PKT") == 0 && a.ssid == 12, "parse with SSID");
	ax25l_addr_text(&a, t);
	CHECK(strcmp(t, "GB7PKT-12") == 0, "text %s", t);
	CHECK(ax25l_addr_parse("G0ABC", &a) && a.ssid == 0, "parse without SSID");
	CHECK(!ax25l_addr_parse("G0ABCDE", &a) && !ax25l_addr_parse("G0ABC-16", &a) && !ax25l_addr_parse("", &a) &&
	      !ax25l_addr_parse("G0-", &a), "bad ones refused");
}

static void test_clean(void)
{
	setup();
	CHECK(ax25_link_connect(&A.l, "GB7PKT", 0, NULL, 0, now), "connect starts");
	run(2000);
	CHECK(ax25_link_up(&A.l) && ax25_link_up(&B.l), "connected (A %d, B %d)", A.l.state, B.l.state);
	CHECK(A.nev == 1 && A.ev[0] == AX25_EV_CONNECTED && B.nev == 1 && B.ev[0] == AX25_EV_CONNECTED, "events");
	transfer(3000, 2000, 300000, "clean");
	CHECK(A.l.retries == 0 && B.l.retries == 0, "no retries on a clean channel (%u, %u)", A.l.retries, B.l.retries);
	ax25_link_disconnect(&A.l, now);
	run(3000);
	CHECK(A.l.state == AX25_DISCONNECTED && B.l.state == AX25_DISCONNECTED, "disconnected");
	CHECK(A.ev[A.nev - 1] == AX25_EV_DISCONNECTED && B.ev[B.nev - 1] == AX25_EV_DISCONNECTED, "disconnect events");
}

static void test_lossy(unsigned pct)
{
	char what[32];
	snprintf(what, sizeof what, "%u%% loss", pct);
	setup();
	loss_pct = pct;
	ax25_link_connect(&A.l, "GB7PKT", 0, NULL, 0, now);
	run(30000);
	CHECK(ax25_link_up(&A.l) && ax25_link_up(&B.l), "%s: connected", what);
	transfer(2500, 1500, 1200000, what);
	printf("  %s: A sent %u frames (%u retries, %u REJ), B %u (%u retries, %u REJ)\n", what, A.frames_out,
	       A.l.retries, A.l.rejects, B.frames_out, B.l.retries, B.l.rejects);
	loss_pct = 0;
}

static void test_absent(void)
{
	setup();
	ax25_link_connect(&A.l, "G9XYZ", 0, NULL, 0, now);	// nobody: B ignores a frame not for it
	run(4000u * 12u);
	CHECK(A.l.state == AX25_DISCONNECTED && A.nev == 1 && A.ev[0] == AX25_EV_FAILED, "no answer: failed (state %d)",
	      A.l.state);
	CHECK(A.frames_out == A.l.n2, "n2 SABMs in all, the first counted (%u)", A.frames_out);
}

// A user's cancel while our SABM is unanswered stops at once, silently; a disconnect waits for the answer
static void test_cancel(void)
{
	setup();
	ax25_link_connect(&A.l, "G9XYZ", 0, NULL, 0, now);
	unsigned sent = A.frames_out;
	ax25_link_abort(&A.l, now);
	run(4000u * 12u);
	CHECK(A.l.state == AX25_DISCONNECTED && A.nev == 1 && A.ev[0] == AX25_EV_DISCONNECTED && A.frames_out == sent,
	      "abort: disconnected, no more frames (%u)", A.frames_out);
	setup();
	ax25_link_connect(&A.l, "G9XYZ", 0, NULL, 0, now);
	ax25_link_disconnect(&A.l, now);
	CHECK(A.l.state == AX25_AWAITING_CONNECTION && A.l.disc_held, "disconnect: held while the SABM is unanswered");
	run(4000u * 12u);
	CHECK(A.l.state == AX25_DISCONNECTED && A.frames_out == A.l.n2, "disconnect held: the SABMs run out (%u)",
	      A.frames_out);
}

static void test_refused(void)
{
	setup();
	B.l.accept = false;
	ax25_link_connect(&A.l, "GB7PKT", 0, NULL, 0, now);
	run(2000);
	CHECK(A.l.state == AX25_DISCONNECTED && A.nev == 1 && A.ev[0] == AX25_EV_BUSY, "DM: busy");
}

static void test_digi(void)
{
	setup();
	digi_in_path = true;
	ax25l_addr_t d = { "DIGI", 1 };
	ax25_link_connect(&A.l, "GB7PKT", 0, &d, 1, now);
	run(6000);
	CHECK(ax25_link_up(&A.l) && ax25_link_up(&B.l), "connected through a digipeater");
	CHECK(B.l.ndigis == 1 && strcmp(B.l.digis[0].call, "DIGI") == 0, "B's path back through it");
	transfer(1000, 600, 300000, "via DIGI-1");
	digi_in_path = false;
}

static void test_reset_and_disc_from_peer(void)
{
	setup();
	ax25_link_connect(&A.l, "GB7PKT", 0, NULL, 0, now);
	run(2000);
	ax25_link_disconnect(&B.l, now);	// the other end hangs up
	run(3000);
	CHECK(A.l.state == AX25_DISCONNECTED && A.ev[A.nev - 1] == AX25_EV_DISCONNECTED, "peer's DISC");
}

int main(void)
{
	trace = getenv("LINK_TRACE") != NULL;
	test_addr();
	test_clean();
	test_lossy(10);
	test_lossy(25);
	for (uint32_t seed = 1; seed <= 5; seed++) {	// more data, other loss patterns
		rnd_state = seed * 7919u;
		setup();
		loss_pct = 15;
		ax25_link_connect(&A.l, "GB7PKT", 0, NULL, 0, now);
		run(30000);
		transfer(6000, 6000, 3000000, "15% loss, 6 KB each way");
		loss_pct = 0;
	}
	test_absent();
	test_cancel();
	test_refused();
	test_digi();
	test_reset_and_disc_from_peer();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
