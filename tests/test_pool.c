// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Several AX.25 links from one address (src/pkt/ax25_pool.c) on a shared channel: users connecting to the node, the
// node connecting out, a full node refusing with DM, data each way per link, and whole datagrams over PID 0xCF.
#include <stdio.h>
#include <string.h>

#include "ax25_pool.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ---- the channel: every frame goes to every station, one tick later ----
#define QMAX 128
typedef struct { uint8_t f[AX25_LINK_FRAME_MAX]; size_t n; } pkt_t;
static pkt_t q[QMAX], cur[QMAX];
static int qn;
static uint32_t now;

static void chan_send(const uint8_t *f, size_t n)
{
	if (qn < QMAX) {
		memcpy(q[qn].f, f, n);
		q[qn].n = n;
		qn++;
	}
}

// ---- the node: a pool of slots ----
#define SLOTS 2
static ax25_pool_slot_t slots[SLOTS];
static ax25_pool_t pool;
typedef struct {
	uint8_t data[2048];
	size_t n;
	int ndeliver;		// deliveries (datagram boundaries)
	size_t first_len[8];	// the first few deliveries' lengths
	uint8_t pid;
	int ev[16], nev;
} node_link_t;
static node_link_t nl[SLOTS];

static void node_send(const uint8_t *f, size_t n, void *ctx) { (void)ctx; chan_send(f, n); }
static void node_deliver(uint8_t i, uint8_t pid, const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	node_link_t *x = &nl[i];
	if (x->ndeliver < 8)
		x->first_len[x->ndeliver] = n;
	x->ndeliver++;
	x->pid = pid;
	if (x->n + n <= sizeof(x->data)) {
		memcpy(x->data + x->n, d, n);
		x->n += n;
	}
}
static void node_event(uint8_t i, ax25_event_t ev, void *ctx)
{
	(void)ctx;
	if (nl[i].nev < 16)
		nl[i].ev[nl[i].nev++] = ev;
}
static const ax25_pool_ops_t node_ops = { node_send, node_deliver, node_event };

// ---- a remote station: one link ----
typedef struct {
	ax25_link_t l;
	uint8_t data[2048];
	size_t n;
	int ndeliver;
	uint8_t pid;
	int ev[16], nev;
} remote_t;
static remote_t R[3];

static void rem_send(const uint8_t *f, size_t n, void *ctx) { (void)ctx; chan_send(f, n); }
static void rem_deliver(const uint8_t *d, size_t n, void *ctx)
{
	remote_t *r = ctx;
	r->ndeliver++;
	r->pid = r->l.rx_pid;
	if (r->n + n <= sizeof(r->data)) {
		memcpy(r->data + r->n, d, n);
		r->n += n;
	}
}
static void rem_event(ax25_event_t ev, void *ctx)
{
	remote_t *r = ctx;
	if (r->nev < 16)
		r->ev[r->nev++] = ev;
}
static const ax25_link_ops_t rem_ops = { rem_send, rem_deliver, rem_event };

static const char *const RCALL[3] = { "M0AAA", "M0BBB", "M0CCC" };

static void setup(void)
{
	memset(q, 0, sizeof q);
	memset(cur, 0, sizeof cur);
	qn = 0;
	now = 1000;
	memset(nl, 0, sizeof nl);
	memset(R, 0, sizeof R);
	ax25_pool_init(&pool, slots, SLOTS, &node_ops, NULL, "G0NOD", 1);
	for (int i = 0; i < 3; i++) {
		ax25_link_init(&R[i].l, &rem_ops, &R[i], RCALL[i], 0);
		R[i].l.accept = true;
	}
}

static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 20) {
		now += 20;
		int n = qn;
		memcpy(cur, q, sizeof(pkt_t) * (size_t)n);
		qn = 0;
		for (int k = 0; k < n; k++) {
			ax25_pool_rx(&pool, cur[k].f, cur[k].n, now);
			for (int i = 0; i < 3; i++)
				ax25_link_rx(&R[i].l, cur[k].f, cur[k].n, now);
		}
		ax25_pool_tick(&pool, now);
		for (int i = 0; i < 3; i++)
			ax25_link_tick(&R[i].l, now);
	}
}

static bool has_ev(const int *ev, int n, ax25_event_t e)
{
	for (int i = 0; i < n; i++)
		if (ev[i] == (int)e)
			return true;
	return false;
}

// Two stations connect to the node and talk, each on its own link
static void test_users(void)
{
	setup();
	ax25_link_connect(&R[0].l, "G0NOD", 1, NULL, 0, now);
	ax25_link_connect(&R[1].l, "G0NOD", 1, NULL, 0, now);
	run(500);
	CHECK(ax25_link_up(&R[0].l) && ax25_link_up(&R[1].l), "both connected");
	CHECK(ax25_pool_free(&pool) == 0, "no slot left, free %u", ax25_pool_free(&pool));
	int a = ax25_pool_find(&pool, &R[0].l.me), b = ax25_pool_find(&pool, &R[1].l.me);
	CHECK(a >= 0 && b >= 0 && a != b, "found %d %d", a, b);
	CHECK(has_ev(nl[a].ev, nl[a].nev, AX25_EV_CONNECTED), "node told of the connection");

	ax25_link_send(&R[0].l, (const uint8_t *)"hello from A", 12, now);
	ax25_link_send(&R[1].l, (const uint8_t *)"hello from B", 12, now);
	run(1000);
	CHECK(nl[a].n == 12 && memcmp(nl[a].data, "hello from A", 12) == 0, "A's data on A's link");
	CHECK(nl[b].n == 12 && memcmp(nl[b].data, "hello from B", 12) == 0, "B's data on B's link");

	ax25_link_send(ax25_pool_link(&pool, (uint8_t)a), (const uint8_t *)"reply A", 7, now);
	ax25_link_send(ax25_pool_link(&pool, (uint8_t)b), (const uint8_t *)"reply B", 7, now);
	run(1000);
	CHECK(R[0].n == 7 && memcmp(R[0].data, "reply A", 7) == 0, "reply to A");
	CHECK(R[1].n == 7 && memcmp(R[1].data, "reply B", 7) == 0, "reply to B");

	// A third station finds the node full: DM, which ends its connect with BUSY
	ax25_link_connect(&R[2].l, "G0NOD", 1, NULL, 0, now);
	run(500);
	CHECK(!ax25_link_up(&R[2].l), "third refused");
	CHECK(has_ev(R[2].ev, R[2].nev, AX25_EV_BUSY), "third got DM (busy)");
	CHECK(pool.refused >= 1, "refused counted %u", pool.refused);
	CHECK(ax25_link_up(&R[0].l) && ax25_link_up(&R[1].l), "the others undisturbed");

	// One leaves; the slot is free again and the third gets in
	ax25_link_disconnect(&R[0].l, now);
	run(500);
	CHECK(ax25_pool_free(&pool) == 1, "slot freed, free %u", ax25_pool_free(&pool));
	ax25_link_connect(&R[2].l, "G0NOD", 1, NULL, 0, now);
	run(500);
	CHECK(ax25_link_up(&R[2].l), "third in after one left");
}

// The node connects out; two links to one station are refused
static void test_connect_out(void)
{
	setup();
	int i = ax25_pool_connect(&pool, "M0BBB", 0, NULL, 0, now);
	CHECK(i >= 0, "connect out %d", i);
	CHECK(ax25_pool_connect(&pool, "M0BBB", 0, NULL, 0, now) == -1, "no second link to the same station");
	run(500);
	CHECK(ax25_link_up(&R[1].l) && ax25_link_up(ax25_pool_link(&pool, (uint8_t)i)), "up both ends");
	CHECK(has_ev(nl[i].ev, nl[i].nev, AX25_EV_CONNECTED), "connected event");
	CHECK(ax25_pool_connect(&pool, "M0CCC", 0, NULL, 0, now) >= 0, "a second, different station");
	CHECK(ax25_pool_connect(&pool, "M0AAA", 0, NULL, 0, now) == -1, "pool full");
}

// A pool that doesn't accept answers DM to a SABM
static void test_no_accept(void)
{
	setup();
	pool.accept = false;
	ax25_link_connect(&R[0].l, "G0NOD", 1, NULL, 0, now);
	run(500);
	CHECK(!ax25_link_up(&R[0].l) && has_ev(R[0].ev, R[0].nev, AX25_EV_BUSY), "refused with DM");
	CHECK(ax25_pool_free(&pool) == SLOTS, "no slot held");
}

// A frame for another station is not ours
static void test_not_ours(void)
{
	setup();
	ax25_link_connect(&R[0].l, "G0XYZ", 1, NULL, 0, now);
	run(300);
	CHECK(qn == 0 || !ax25_link_up(&R[0].l), "nobody answers for G0XYZ");
	CHECK(ax25_pool_free(&pool) == SLOTS, "pool untouched");
}

// Datagrams over PID 0xCF: each is one I frame, never merged or split, with the PID kept
static void test_datagrams(void)
{
	setup();
	ax25_pool_link(&pool, 0)->k = 2;
	int i = ax25_pool_connect(&pool, "M0AAA", 0, NULL, 0, now);
	R[0].l.pid = AX25_LINK_PID_NETROM;
	run(300);
	ax25_link_t *l = ax25_pool_link(&pool, (uint8_t)i);
	l->pid = AX25_LINK_PID_NETROM;
	l->paclen = 128;
	CHECK(ax25_link_up(l), "interlink up");
	uint8_t d1[40], d2[7], d3[100];
	memset(d1, 1, sizeof d1);
	memset(d2, 2, sizeof d2);
	memset(d3, 3, sizeof d3);
	CHECK(ax25_link_send_msg(l, d1, sizeof d1, now), "d1 in");
	CHECK(ax25_link_send_msg(l, d2, sizeof d2, now), "d2 in");
	CHECK(!ax25_link_send_msg(l, d3, sizeof d3, now), "window of 2 is full");
	CHECK(!ax25_link_msg_room(l), "no room");
	run(400);
	CHECK(R[0].ndeliver == 2, "two deliveries, not one merged: %d", R[0].ndeliver);
	CHECK(R[0].n == 47 && R[0].data[0] == 1 && R[0].data[40] == 2, "bytes in order");
	CHECK(R[0].pid == AX25_LINK_PID_NETROM, "PID 0xCF seen: %02x", R[0].pid);
	CHECK(ax25_link_msg_room(l), "room again after the acknowledgement");
	CHECK(ax25_link_send_msg(l, d3, sizeof d3, now), "d3 in");
	CHECK(!ax25_link_send_msg(l, d3, 0, now), "empty refused");
	uint8_t big[AX25_LINK_PACLEN_MAX + 1];
	memset(big, 9, sizeof big);
	CHECK(!ax25_link_send_msg(l, big, sizeof big, now), "above paclen refused");

	// And the other way: the remote's datagrams arrive whole with the PID
	R[0].l.pid = AX25_LINK_PID_NETROM;
	run(400);
	nl[i].ndeliver = 0;
	nl[i].n = 0;
	CHECK(ax25_link_send_msg(&R[0].l, d2, sizeof d2, now), "remote datagram 1");
	CHECK(ax25_link_send_msg(&R[0].l, d1, sizeof d1, now), "remote datagram 2");
	run(400);
	CHECK(nl[i].ndeliver == 2 && nl[i].first_len[0] == 7 && nl[i].first_len[1] == 40, "node got both whole: %d", nl[i].ndeliver);
	CHECK(nl[i].pid == AX25_LINK_PID_NETROM, "PID seen by the node");
}

// Datagrams survive a lossy channel: lost frames are resent, still whole and in order
static void test_datagrams_lossy(void)
{
	setup();
	int i = ax25_pool_connect(&pool, "M0AAA", 0, NULL, 0, now);
	ax25_link_t *l = ax25_pool_link(&pool, (uint8_t)i);
	l->pid = AX25_LINK_PID_NETROM;
	l->k = 2;
	run(300);
	CHECK(ax25_link_up(l), "up");
	uint32_t rs = 99;
	int sent = 0;
	uint8_t d[30];
	for (int t = 0; t < 4000 && sent < 40; t++) {
		d[0] = (uint8_t)sent;
		memset(d + 1, (uint8_t)sent, sizeof d - 1);
		if (ax25_link_send_msg(l, d, (size_t)(5 + sent % 25), now))
			sent++;
		// drop about a fifth of what is in flight
		for (int k = 0; k < qn; k++) {
			rs = rs * 1103515245u + 12345u;
			if (((rs >> 16) % 5u) == 0) {
				q[k] = q[qn - 1];
				qn--;
				k--;
			}
		}
		run(20);
	}
	run(60000);
	CHECK(sent == 40, "all queued: %d", sent);
	CHECK(R[0].ndeliver == 40, "all delivered once: %d", R[0].ndeliver);
	size_t at = 0;
	bool ok = true;
	for (int k = 0; k < 40 && ok; k++) {
		size_t len = (size_t)(5 + k % 25);
		for (size_t j = 0; j < len; j++)
			if (at + j >= R[0].n || R[0].data[at + j] != (uint8_t)k)
				ok = false;
		at += len;
	}
	CHECK(ok && at == R[0].n, "content and order intact (%zu bytes)", R[0].n);
}

int main(void)
{
	test_users();
	test_connect_out();
	test_no_accept();
	test_not_ours();
	test_datagrams();
	test_datagrams_lossy();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
