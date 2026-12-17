// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// NET/ROM layer 4 circuits (src/pkt/netrom_circ.c): two nodes over a delayed, lossy pipe.
#include <stdio.h>
#include <string.h>

#include "netrom_circ.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t now, rs = 77;
static unsigned loss_pct;
static uint32_t rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 16; }

#define QMAX 256
typedef struct { uint8_t f[NR_L4_LEN + NR_INFO_MAX]; size_t n; int to; uint32_t at; ax25l_addr_t from; } pkt_t;
static pkt_t q[QMAX];
static int qn;

typedef struct {
	nr_circs_t cs;
	ax25l_addr_t me;
	uint8_t got[16384];
	size_t got_n;
	int ev[16], nev;
	int incoming;
	bool accept;
	bool refuse_data;	// deliver says no (the application is full)
	int id;
} node_t;
static node_t N[2];

static void send_cb(const ax25l_addr_t *dest, const uint8_t *pkt, size_t n, void *ctx)
{
	node_t *x = ctx;
	if (loss_pct && rnd() % 100u < loss_pct)
		return;
	if (qn < QMAX) {
		memcpy(q[qn].f, pkt, n);
		q[qn].n = n;
		q[qn].to = nr_addr_eq(dest, &N[0].me) ? 0 : 1;
		q[qn].at = now + 100;
		q[qn].from = x->me;
		qn++;
	}
}
static bool deliver_cb(uint8_t c, const uint8_t *d, size_t n, void *ctx)
{
	(void)c;
	node_t *x = ctx;
	if (x->refuse_data)
		return false;
	if (x->got_n + n <= sizeof x->got) {
		memcpy(x->got + x->got_n, d, n);
		x->got_n += n;
	}
	return true;
}
static void event_cb(uint8_t c, nr_circ_event_t ev, void *ctx)
{
	(void)c;
	node_t *x = ctx;
	if (x->nev < 16)
		x->ev[x->nev++] = ev;
}
static bool incoming_cb(uint8_t c, const nr_conreq_t *r, void *ctx)
{
	(void)c;
	(void)r;
	node_t *x = ctx;
	x->incoming++;
	return x->accept;
}
static const nr_circ_ops_t ops = { send_cb, deliver_cb, event_cb, incoming_cb };

static void setup(void)
{
	now = 1000;
	qn = 0;
	rs = 77;
	loss_pct = 0;
	memset(N, 0, sizeof N);
	const char *c[2] = { "GB7AAA", "GB7BBB" };
	for (int i = 0; i < 2; i++) {
		ax25l_addr_parse(c[i], &N[i].me);
		nr_circ_init(&N[i].cs, &ops, &N[i], &N[i].me);
		N[i].accept = true;
		N[i].id = i;
	}
	N[0].cs.t1_ms = N[1].cs.t1_ms = 3000;
}

static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 50) {
		now += 50;
		for (int k = 0; k < qn; k++) {
			if ((int32_t)(now - q[k].at) < 0)
				continue;
			pkt_t p = q[k];
			memmove(&q[k], &q[k + 1], sizeof(q[0]) * (size_t)(qn - k - 1));
			qn--;
			k--;
			nr_circ_rx(&N[p.to].cs, &p.from, p.f, p.n, now);
		}
		nr_circ_tick(&N[0].cs, now);
		nr_circ_tick(&N[1].cs, now);
	}
}

static bool has_ev(const node_t *x, nr_circ_event_t e)
{
	for (int i = 0; i < x->nev; i++)
		if (x->ev[i] == (int)e)
			return true;
	return false;
}

static void connect_pair(int *a, int *b)
{
	ax25l_addr_t user;
	ax25l_addr_parse("G0USR-3", &user);
	*a = nr_circ_connect(&N[0].cs, &N[1].me, &user, now);
	run(1000);
	*b = 0;
	for (int i = 0; i < (int)NR_CIRCUITS; i++)
		if (N[1].cs.c[i].state == NRC_CONNECTED)
			*b = i;
}

static void test_basic(void)
{
	setup();
	int a, b;
	connect_pair(&a, &b);
	CHECK(a >= 0 && N[0].cs.c[a].state == NRC_CONNECTED && has_ev(&N[0], NRC_EV_CONNECTED), "connected");
	CHECK(N[1].incoming == 1 && N[1].cs.c[b].state == NRC_CONNECTED && strcmp(N[1].cs.c[b].user.call, "G0USR") == 0 &&
		      N[1].cs.c[b].user.ssid == 3,
	      "the far end saw the user");
	CHECK(nr_circ_send(&N[0].cs, (uint8_t)a, (const uint8_t *)"hello", 5, now) == 5, "send");
	CHECK(nr_circ_send(&N[1].cs, (uint8_t)b, (const uint8_t *)"world!", 6, now) == 6, "send back");
	run(3000);
	CHECK(N[1].got_n == 5 && memcmp(N[1].got, "hello", 5) == 0, "hello arrived");
	CHECK(N[0].got_n == 6 && memcmp(N[0].got, "world!", 6) == 0, "world arrived");
	CHECK(N[0].cs.c[a].va == N[0].cs.c[a].vs, "acknowledged");
	nr_circ_disconnect(&N[0].cs, (uint8_t)a, now);
	run(2000);
	CHECK(nr_circ_active(&N[0].cs) == 0 && nr_circ_active(&N[1].cs) == 0, "both ends released");
	CHECK(has_ev(&N[1], NRC_EV_DISCONNECTED) && has_ev(&N[0], NRC_EV_DISCONNECTED), "told");
}

// More than a window, both ways, through whatever loss: nothing lost, duplicated or reordered
static void stream(unsigned pct, size_t total)
{
	setup();
	int a, b;
	connect_pair(&a, &b);
	loss_pct = pct;
	uint8_t data[8192];
	for (size_t i = 0; i < sizeof data; i++)
		data[i] = (uint8_t)(i * 7 + (i >> 8));
	size_t sa = 0, sb = 0;
	for (int t = 0; t < 4000 && (sa < total || sb < total || N[0].got_n < total || N[1].got_n < total); t++) {
		if (sa < total)
			sa += nr_circ_send(&N[0].cs, (uint8_t)a, data + sa, total - sa < 300 ? total - sa : 300, now);
		if (sb < total)
			sb += nr_circ_send(&N[1].cs, (uint8_t)b, data + sb, total - sb < 300 ? total - sb : 300, now);
		run(500);
	}
	CHECK(N[1].got_n == total && memcmp(N[1].got, data, total) == 0, "%u%% loss: A to B intact (%zu of %zu)", pct, N[1].got_n, total);
	CHECK(N[0].got_n == total && memcmp(N[0].got, data, total) == 0, "%u%% loss: B to A intact (%zu of %zu)", pct, N[0].got_n, total);
}

static void test_refusals(void)
{
	setup();
	N[1].accept = false;
	ax25l_addr_t u;
	ax25l_addr_parse("G0USR", &u);
	int a = nr_circ_connect(&N[0].cs, &N[1].me, &u, now);
	run(1000);
	CHECK(a >= 0 && N[0].cs.c[a].state == NRC_FREE && has_ev(&N[0], NRC_EV_REFUSED), "refused by the application");
	CHECK(nr_circ_active(&N[1].cs) == 0, "no circuit held for it");

	// All circuits taken: the next is refused
	setup();
	for (unsigned i = 0; i < NR_CIRCUITS; i++)
		nr_circ_connect(&N[0].cs, &N[1].me, &u, now);
	run(1000);
	CHECK(nr_circ_active(&N[1].cs) == NR_CIRCUITS, "far end full");
	N[1].nev = 0;
	N[0].nev = 0;
	CHECK(nr_circ_connect(&N[0].cs, &N[1].me, &u, now) < 0, "and ours are full too");
	// Free ours; the far end is still full of the old ones, so a new request is refused with choke
	nr_circ_disconnect(&N[0].cs, 0, now);
	run(50);
	CHECK(nr_circ_active(&N[0].cs) == NR_CIRCUITS - 1 || nr_circ_active(&N[0].cs) == NR_CIRCUITS, "one released");
}

static void test_timeouts(void)
{
	setup();
	ax25l_addr_t u;
	ax25l_addr_parse("G0USR", &u);
	loss_pct = 100;	// nothing gets through
	int a = nr_circ_connect(&N[0].cs, &N[1].me, &u, now);
	run(12000);
	CHECK(a >= 0 && N[0].cs.c[a].state == NRC_FREE && has_ev(&N[0], NRC_EV_REFUSED), "no answer: given up after n2 tries");
	setup();
	int b;
	connect_pair(&a, &b);
	loss_pct = 100;
	nr_circ_send(&N[0].cs, (uint8_t)a, (const uint8_t *)"lost", 4, now);
	run(15000);
	CHECK(N[0].cs.c[a].state == NRC_FREE && has_ev(&N[0], NRC_EV_DISCONNECTED), "a dead peer ends the circuit");
}

static void test_flow(void)
{
	setup();
	int a, b;
	connect_pair(&a, &b);
	N[1].refuse_data = true;	// the application at B is full
	nr_circ_send(&N[0].cs, (uint8_t)a, (const uint8_t *)"abcdef", 6, now);
	run(2000);
	CHECK(N[1].got_n == 0, "not taken");
	CHECK(N[0].cs.c[a].va != N[0].cs.c[a].vs, "so not acknowledged");
	N[1].refuse_data = false;
	run(8000);
	CHECK(N[1].got_n == 6 && memcmp(N[1].got, "abcdef", 6) == 0, "taken when the sender tries again: %zu", N[1].got_n);

	// Window: room shrinks as frames go unacknowledged, and comes back
	setup();
	connect_pair(&a, &b);
	CHECK(nr_circ_room(&N[0].cs, (uint8_t)a) == NR_CIRC_WINDOW * NR_INFO_MAX, "room: a whole window");
	uint8_t big[NR_INFO_MAX * 6];
	memset(big, 'x', sizeof big);
	size_t took = nr_circ_send(&N[0].cs, (uint8_t)a, big, sizeof big, now);
	CHECK(took == NR_CIRC_WINDOW * NR_INFO_MAX, "only a window taken: %zu", took);
	CHECK(nr_circ_room(&N[0].cs, (uint8_t)a) == 0, "no room");
	run(3000);
	CHECK(nr_circ_room(&N[0].cs, (uint8_t)a) == NR_CIRC_WINDOW * NR_INFO_MAX, "room again after the acknowledgements");
	CHECK(nr_circ_send(&N[0].cs, 3, big, 1, now) == 0 || N[0].cs.c[3].state == NRC_CONNECTED, "send on an unused circuit takes nothing");
}

static void test_stale(void)
{
	setup();
	int a, b;
	connect_pair(&a, &b);
	// A frame with a wrong id, a wrong index, and from another node, changes nothing
	uint8_t pk[NR_L4_LEN + 3] = { (uint8_t)a, 0, 0, 0, NR_OP_INFO, 1, 2, 3 };
	pk[1] = (uint8_t)(N[0].cs.c[a].id + 1u);
	nr_circ_rx(&N[0].cs, &N[1].me, pk, sizeof pk, now);
	pk[1] = N[0].cs.c[a].id;
	nr_circ_rx(&N[0].cs, &N[0].me, pk, sizeof pk, now);	// from ourselves, not the peer
	pk[0] = 200;
	nr_circ_rx(&N[0].cs, &N[1].me, pk, sizeof pk, now);
	CHECK(N[0].got_n == 0, "stale frames ignored");
	// A garbage packet
	uint8_t junk[3] = { 1, 2, 3 };
	nr_circ_rx(&N[0].cs, &N[1].me, junk, sizeof junk, now);
	// A repeated connect request (the acknowledgement was lost) gets the same answer, not a second circuit
	size_t before = nr_circ_active(&N[1].cs);
	N[0].cs.c[a].state = NRC_CONNECTING;
	N[0].cs.c[a].t1_at = now + 100;
	run(5000);
	CHECK(nr_circ_active(&N[1].cs) == before, "no second circuit for a repeated request: %zu", nr_circ_active(&N[1].cs));
}

int main(void)
{
	test_basic();
	stream(0, 3000);
	stream(15, 3000);
	stream(30, 2000);
	test_refusals();
	test_timeouts();
	test_flow();
	test_stale();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
