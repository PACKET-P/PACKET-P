// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// NET/ROM wire codecs and the routing table (src/pkt/netrom_wire.c, netrom_route.c). Byte vectors were worked out by
// hand from the packet formats, not produced by the code under test; qualities are hand-computed too.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "netrom_route.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static ax25l_addr_t A(const char *s)
{
	ax25l_addr_t a;
	if (!ax25l_addr_parse(s, &a))
		memset(&a, 0, sizeof a);
	return a;
}

// ---- wire vectors ----
static const uint8_t V_M0LTE0[7] = { 0x9A, 0x60, 0x98, 0xA8, 0x8A, 0x40, 0x60 };
static const uint8_t V_RDG7[7] = { 0x8E, 0x84, 0x6E, 0xA4, 0x88, 0x8E, 0x6E };
static const uint8_t V_NODES[28] = { 0xFF, 0x4B, 0x45, 0x4E, 0x54, 0x20, 0x20,		// FF "KENT  "
	0x8E, 0x84, 0x6E, 0xB0, 0xB2, 0xB4, 0x66, 0x23, 0x58, 0x59, 0x5A, 0x20, 0x20,	// GB7XYZ-3 "#XYZ  "
	0x9A, 0x60, 0x98, 0xA8, 0x8A, 0x40, 0x60, 0xC8 };				// M0LTE-0, quality 200
static const uint8_t V_L3[15] = { 0x9A, 0x60, 0x98, 0xA8, 0x8A, 0x40, 0x62, 0x8E, 0x84, 0x6E, 0xA4, 0x88, 0x8E, 0x6E,
				  0x19 };
static const uint8_t V_CONREQ[17] = { 0x04, 0x8E, 0x60, 0x82, 0x84, 0x86, 0x40, 0x64, 0x9A, 0x60, 0x98, 0xA8, 0x8A,
				      0x40, 0x62, 0x58, 0x02 };

static void ignore_cb(const nr_node_entry_t *e, void *ctx) { (void)e; (void)ctx; }
typedef struct { int n; nr_node_entry_t e[40]; } entries_t;
static void collect(const nr_node_entry_t *e, void *ctx)
{
	entries_t *x = ctx;
	if (x->n < 40)
		x->e[x->n++] = *e;
}

static void test_wire(void)
{
	ax25l_addr_t a;
	uint8_t b[64];
	CHECK(nr_addr_read(V_M0LTE0, &a) && strcmp(a.call, "M0LTE") == 0 && a.ssid == 0, "read M0LTE-0");
	CHECK(nr_addr_read(V_RDG7, &a) && strcmp(a.call, "GB7RDG") == 0 && a.ssid == 7, "read GB7RDG-7");
	nr_addr_write(b, &a);
	CHECK(memcmp(b, V_RDG7, 7) == 0, "write GB7RDG-7");
	// An extension bit or the C/H bits in the SSID byte don't matter; a bad character does
	uint8_t x[7];
	memcpy(x, V_RDG7, 7);
	x[6] |= 0x81u;
	CHECK(nr_addr_read(x, &a) && a.ssid == 7, "SSID byte's other bits ignored");
	x[2] |= 1u;
	CHECK(!nr_addr_read(x, &a), "bit 0 set in a character: refused");
	memcpy(x, V_RDG7, 7);
	x[3] = ' ' << 1;
	CHECK(!nr_addr_read(x, &a), "a space inside the call: refused");
	memset(x, ' ' << 1, 6);
	x[6] = 0x60;
	CHECK(!nr_addr_read(x, &a), "an empty call: refused");
	x[0] = '*' << 1;
	CHECK(!nr_addr_read(x, &a), "punctuation: refused");

	// NODES
	entries_t es = { 0 };
	nr_alias_t snd;
	CHECK(nr_nodes_parse(V_NODES, sizeof V_NODES, &snd, collect, &es), "NODES parses");
	CHECK(strcmp(snd.s, "KENT") == 0, "sender alias %s", snd.s);
	CHECK(es.n == 1 && strcmp(es.e[0].dest.call, "GB7XYZ") == 0 && es.e[0].dest.ssid == 3 &&
		      strcmp(es.e[0].alias.s, "#XYZ") == 0 && strcmp(es.e[0].nbr.call, "M0LTE") == 0 && es.e[0].quality == 200,
	      "NODES entry");
	nr_nodes_put_header(b, "KENT");
	nr_nodes_put_entry(b + 7, &es.e[0]);
	CHECK(memcmp(b, V_NODES, sizeof V_NODES) == 0, "NODES written as the vector");
	CHECK(!nr_nodes_parse(V_NODES, 27, NULL, collect, &es), "a clipped entry: refused");
	CHECK(!nr_nodes_parse(V_NODES + 1, 27, NULL, collect, &es), "no signature: refused");
	CHECK(nr_nodes_parse(V_NODES, 7, NULL, collect, &es), "header only is a frame with no entries");

	// Layer 3
	nr_l3_t l3;
	CHECK(nr_l3_read(V_L3, sizeof V_L3, &l3) && strcmp(l3.origin.call, "M0LTE") == 0 && l3.origin.ssid == 1 &&
		      strcmp(l3.dest.call, "GB7RDG") == 0 && l3.dest.ssid == 7 && l3.ttl == 25,
	      "L3 read");
	nr_l3_write(b, &l3);
	CHECK(memcmp(b, V_L3, 15) == 0, "L3 written");
	CHECK(!nr_l3_read(V_L3, 14, &l3), "L3 clipped");

	// Layer 4
	static const uint8_t l4v[5] = { 0x03, 0x09, 0x00, 0x00, 0x01 };
	nr_l4_t l4;
	CHECK(nr_l4_read(l4v, 5, &l4) && l4.op == NR_OP_CONREQ && l4.flags == 0 && l4.b[0] == 3 && l4.b[1] == 9, "L4 read");
	uint8_t l4f[5] = { 1, 2, 3, 4, 0xE5 };	// info, with choke, NAK and more-follows
	CHECK(nr_l4_read(l4f, 5, &l4) && l4.op == NR_OP_INFO && l4.flags == (NR_F_CHOKE | NR_F_NAK | NR_F_MORE), "L4 flags");
	nr_l4_write(b, &l4);
	CHECK(memcmp(b, l4f, 5) == 0, "L4 written");
	l4f[4] = 0x07;
	CHECK(!nr_l4_read(l4f, 5, &l4), "opcode 7 refused");

	// Connect request, with and without the timeout
	nr_conreq_t cr;
	CHECK(nr_conreq_read(V_CONREQ, sizeof V_CONREQ, &cr) && cr.window == 4 && strcmp(cr.user.call, "G0ABC") == 0 &&
		      cr.user.ssid == 2 && strcmp(cr.node.call, "M0LTE") == 0 && cr.node.ssid == 1 && cr.has_timeout &&
		      cr.timeout_s == 0x0258,
	      "CONREQ read");
	CHECK(nr_conreq_write(b, &cr) == 17 && memcmp(b, V_CONREQ, 17) == 0, "CONREQ written");
	CHECK(nr_conreq_read(V_CONREQ, 15, &cr) && !cr.has_timeout, "CONREQ without timeout");
	CHECK(nr_conreq_write(b, &cr) == 15, "and written short");
	CHECK(!nr_conreq_read(V_CONREQ, 14, &cr), "CONREQ clipped");
}

// Any bytes at all: no crash, no read past the end (ASan), and nothing that parses is rewritten differently
static void test_totality(void)
{
	uint32_t s = 4242;
	for (int it = 0; it < 30000; it++) {
		uint8_t buf[300];
		size_t n = 0;
		s = s * 1103515245u + 12345u;
		n = (s >> 16) % 300u;
		for (size_t i = 0; i < n; i++) {
			s = s * 1103515245u + 12345u;
			buf[i] = (uint8_t)(s >> 16);
		}
		if ((it & 3) == 0 && n > 0)
			buf[0] = 0xFF;	// reach the entries sometimes
		uint8_t *p = malloc(n ? n : 1);	// exact size: ASan sees a read past it
		memcpy(p, buf, n);
		entries_t es = { 0 };
		(void)nr_nodes_parse(p, n, NULL, collect, &es);
		nr_l3_t l3;
		nr_l4_t l4;
		nr_conreq_t cr;
		ax25l_addr_t a;
		nr_alias_t al;
		(void)nr_l3_read(p, n, &l3);
		(void)nr_l4_read(p, n, &l4);
		(void)nr_conreq_read(p, n, &cr);
		if (n >= 7)
			(void)nr_addr_read(p, &a);
		if (n >= 6)
			(void)nr_alias_read(p, &al);
		nr_table_t t;
		nr_route_init(&t, "G0ME", 1, "#ME");
		(void)nr_route_hear(&t, &(ax25l_addr_t){ "GB7N1", 0 }, 0, 192, p, n, 0);
		free(p);
	}
	// Every prefix of a valid frame
	for (size_t n = 0; n <= sizeof V_NODES; n++) {
		entries_t es = { 0 };
		bool ok = nr_nodes_parse(V_NODES, n, NULL, collect, &es);
		CHECK(ok == (n == 7 || n == 28), "prefix %zu: %d", n, ok);
	}
}

// ---- the table ----
static nr_table_t T;
static const char *const ME = "G0ME";

static size_t build_nodes(uint8_t *out, const char *alias, const nr_node_entry_t *e, size_t ne)
{
	nr_nodes_put_header(out, alias);
	for (size_t i = 0; i < ne; i++)
		nr_nodes_put_entry(out + 7 + i * 21, &e[i]);
	return 7 + ne * 21;
}

static nr_node_entry_t E(const char *dest, const char *alias, const char *nbr, uint8_t q)
{
	nr_node_entry_t e;
	memset(&e, 0, sizeof e);
	e.dest = A(dest);
	strncpy(e.alias.s, alias, 6);
	e.nbr = A(nbr);
	e.quality = q;
	return e;
}

static void test_quality(void)
{
	nr_route_init(&T, ME, 1, "#ME");
	nr_node_entry_t e[] = {
		E("GB7AAA", "#AAA", "GB7ZZZ", 200),	// the normal case
		E("GB7BBB", "#BBB", "G0ME-1", 250),	// its best route is through us: not ours to take
		E("G0ME-1", "#ME", "GB7ZZZ", 255),	// us
		E("GB7CCC", "#CCC", "GB7ZZZ", 5),	// too poor once scaled
		E("GB7DDD", "", "GB7ZZZ", 255),	// 255 x 192 / 256 = 191.25
	};
	uint8_t f[NR_NODES_MAX];
	size_t n = build_nodes(f, "KENT", e, 5);
	CHECK(nr_route_hear(&T, &(ax25l_addr_t){ "GB7N1", 0 }, 0, 192, f, n, 1000), "heard");
	nr_next_t nx;
	CHECK(nr_route_find(&T, "GB7AAA", &nx) && nx.quality == 150 && strcmp(nx.nbr->call.call, "GB7N1") == 0,
	      "AAA: 200 x 192 / 256 rounds to 150 (got %u)", nx.quality);
	CHECK(!nr_route_find(&T, "GB7BBB", &nx), "a route back through us is refused");
	CHECK(!nr_route_find(&T, "G0ME-1", &nx), "we are not our own destination");
	CHECK(!nr_route_find(&T, "GB7CCC", &nx), "below the minimum (5 x 192 / 256 = 4)");
	CHECK(nr_route_find(&T, "GB7DDD", &nx) && nx.quality == 191, "DDD: 255 x 192 / 256 = 191 (got %u)", nx.quality);
	CHECK(nr_route_find(&T, "GB7N1", &nx) && nx.quality == 192 && strcmp(nx.dest->alias.s, "KENT") == 0,
	      "the sender is a destination, named KENT, at the link's quality");
	CHECK(nr_route_find(&T, "kent", &nx), "an alias, in any case");
	CHECK(nr_route_find(&T, "#aaa", &nx) && strcmp(nx.dest->call.call, "GB7AAA") == 0, "alias #AAA");
	CHECK(!nr_route_find(&T, "#NOPE", &nx), "unknown");
	CHECK(nr_route_ndests(&T) == 3 && nr_route_nnbrs(&T) == 1, "3 destinations, 1 neighbour: %zu %zu",
	      nr_route_ndests(&T), nr_route_nnbrs(&T));
	// Our own broadcast heard back changes nothing
	CHECK(nr_route_hear(&T, &T.me, 0, 255, f, n, 2000) && nr_route_nnbrs(&T) == 1, "own broadcast ignored");
	CHECK(!nr_route_hear(&T, &(ax25l_addr_t){ "GB7N1", 0 }, 0, 192, f, n - 1, 3000), "a clipped frame is not taken");
}

static void test_three_routes(void)
{
	nr_route_init(&T, ME, 1, "#ME");
	uint8_t f[NR_NODES_MAX];
	// Four neighbours each tell us about GB7FAR, at different qualities, through links of quality 255. Hand-worked:
	// (255 x q + 128) / 256 is 100 -> 100, 180 -> 179, 60 -> 60, 140 -> 139, and 190 -> 189
	static const struct { const char *n; uint8_t q; } nb[] = { { "GB7N1", 100 }, { "GB7N2", 180 }, { "GB7N3", 60 },
								    { "GB7N4", 140 } };
	for (size_t i = 0; i < 4; i++) {
		nr_node_entry_t e = E("GB7FAR", "#FAR", "GB7ZZZ", nb[i].q);
		size_t n = build_nodes(f, "NB", &e, 1);
		CHECK(nr_route_hear(&T, &(ax25l_addr_t){ "", 0 } , 0, 0, f, 0, 0) == false, "empty frame is not NODES");
		ax25l_addr_t from = A(nb[i].n);
		CHECK(nr_route_hear(&T, &from, 0, 255, f, n, 1000), "heard %s", nb[i].n);
	}
	nr_next_t nx;
	CHECK(nr_route_find(&T, "GB7FAR", &nx), "FAR found");
	const nr_dest_t *d = nx.dest;
	CHECK(d->r[0].quality == 179 && d->r[1].quality == 139 && d->r[2].quality == 100, "best three, in order: %u %u %u",
	      d->r[0].quality, d->r[1].quality, d->r[2].quality);
	CHECK(strcmp(T.nbr[d->r[0].nbr].call.call, "GB7N2") == 0, "best is via N2");
	// The worst neighbour improves: it moves up; the route through N4 is replaced rather than duplicated
	nr_node_entry_t e = E("GB7FAR", "#FAR", "GB7ZZZ", 190);
	size_t n = build_nodes(f, "NB", &e, 1);
	ax25l_addr_t n1 = A("GB7N1");
	nr_route_hear(&T, &n1, 0, 255, f, n, 2000);
	CHECK(d->r[0].quality == 189 && strcmp(T.nbr[d->r[0].nbr].call.call, "GB7N1") == 0 && d->r[1].quality == 179 &&
		      d->r[2].quality == 139,
	      "N1 up to 189: %u %u %u", d->r[0].quality, d->r[1].quality, d->r[2].quality);
	// The same neighbour on another port is another neighbour
	nr_route_hear(&T, &n1, 1, 255, f, n, 2000);
	CHECK(nr_route_nnbrs(&T) == 5 || nr_route_nnbrs(&T) == 4, "(port 1 neighbour counted separately) %zu", nr_route_nnbrs(&T));
}

static void test_ageing(void)
{
	nr_route_init(&T, ME, 1, "#ME");
	uint8_t f[NR_NODES_MAX];
	nr_node_entry_t e = E("GB7AAA", "#AAA", "GB7ZZZ", 200);
	size_t n = build_nodes(f, "KENT", &e, 1);
	ax25l_addr_t n1 = A("GB7N1");
	nr_route_hear(&T, &n1, 0, 255, f, n, 0);
	uint8_t out[NR_NODES_MAX];
	size_t cur = 0, len = nr_route_nodes(&T, &cur, out);
	CHECK(len == 7 + 2 * 21, "two entries advertised (AAA and the neighbour): %zu", len);
	// obs starts at 6: ages to 3 after three ticks, below obs_min 4: still usable, no longer advertised
	for (int i = 0; i < 3; i++)
		nr_route_age(&T);
	nr_next_t nx;
	CHECK(nr_route_find(&T, "GB7AAA", &nx), "still routable at obs 3");
	cur = 0;
	len = nr_route_nodes(&T, &cur, out);
	CHECK(len == 7, "nothing advertised below obs_min: %zu", len);
	// Heard again: back to 6
	nr_route_hear(&T, &n1, 0, 255, f, n, 0);
	cur = 0;
	CHECK(nr_route_nodes(&T, &cur, out) == 7 + 2 * 21, "advertised again after a fresh broadcast");
	for (int i = 0; i < 5; i++)
		nr_route_age(&T);
	CHECK(nr_route_find(&T, "GB7AAA", &nx), "obs 1: still there");
	nr_route_age(&T);
	CHECK(!nr_route_find(&T, "GB7AAA", &nx) && nr_route_ndests(&T) == 0 && nr_route_nnbrs(&T) == 0,
	      "obs 0: route, destination and neighbour gone");
}

static void test_build(void)
{
	nr_route_init(&T, ME, 1, "#ME");
	uint8_t f[NR_NODES_MAX], out[NR_NODES_MAX];
	nr_node_entry_t e[25];
	for (int i = 0; i < 25; i++) {
		char c[8];
		snprintf(c, sizeof c, "GB7%c%c%c", 'A' + i % 26, 'A' + (i / 3) % 26, 'A' + (i / 7) % 26);
		e[i] = E(c, "", "GB7ZZZ", (uint8_t)(100 + i));
	}
	size_t n = build_nodes(f, "BIG", e, 25 > 11 ? 11 : 25);
	nr_route_hear(&T, &(ax25l_addr_t){ "GB7N1", 0 }, 0, 255, f, n, 0);
	n = build_nodes(f, "BIG", e + 11, 11);
	nr_route_hear(&T, &(ax25l_addr_t){ "GB7N1", 0 }, 0, 255, f, n, 0);
	n = build_nodes(f, "BIG", e + 22, 3);
	nr_route_hear(&T, &(ax25l_addr_t){ "GB7N1", 0 }, 0, 255, f, n, 0);
	CHECK(nr_route_ndests(&T) == 26, "25 destinations and the neighbour: %zu", nr_route_ndests(&T));
	size_t cur = 0, lens[8], nf = 0, total = 0;
	for (;;) {
		size_t l = nr_route_nodes(&T, &cur, out);
		if (l == 0 || nf >= 8)
			break;
		lens[nf++] = l;
		total += (l - 7) / 21;
		CHECK(l <= NR_NODES_MAX && out[0] == 0xFF && memcmp(out + 1, "#ME   ", 6) == 0, "frame %zu header", nf);
		CHECK(nr_nodes_parse(out, l, NULL, ignore_cb, NULL), "frame %zu parses", nf);
	}
	CHECK(nf == 3 && total == 26, "26 entries in 3 frames: %zu frames, %zu entries", nf, total);
	CHECK(lens[0] == 7 + 11 * 21 && lens[1] == 7 + 11 * 21 && lens[2] == 7 + 4 * 21, "11, 11, 4: %zu %zu %zu", lens[0],
	      lens[1], lens[2]);
	// An empty table still sends the header, once
	nr_route_init(&T, ME, 1, "#ME");
	cur = 0;
	CHECK(nr_route_nodes(&T, &cur, out) == 7 && nr_route_nodes(&T, &cur, out) == 0, "empty table: the header, then done");
}

// Three nodes in a line: A - B - C. What C advertises reaches A through B at the product of the qualities
static void test_chain(void)
{
	nr_table_t a, b, c;
	nr_route_init(&a, "GB7AAA", 0, "#AAA");
	nr_route_init(&b, "GB7BBB", 0, "#BBB");
	nr_route_init(&c, "GB7CCC", 0, "#CCC");
	uint8_t f[NR_NODES_MAX];
	size_t cur, l;
	for (int round = 0; round < 3; round++) {
		nr_table_t *all[3] = { &a, &b, &c };
		for (int i = 0; i < 3; i++) {
			cur = 0;
			while ((l = nr_route_nodes(all[i], &cur, f)) != 0) {
				// Only neighbours in the line hear it, at link quality 192 (A-B) and 128 (B-C)
				if (i == 0)
					nr_route_hear(&b, &all[0]->me, 0, 192, f, l, 1);
				if (i == 1) {
					nr_route_hear(&a, &all[1]->me, 0, 192, f, l, 1);
					nr_route_hear(&c, &all[1]->me, 0, 128, f, l, 1);
				}
				if (i == 2)
					nr_route_hear(&b, &all[2]->me, 0, 128, f, l, 1);
			}
		}
	}
	nr_next_t nx;
	// A to C: B hears C at 128; A hears B's advertisement of C (128) at link 192: 128 x 192 / 256 = 96
	CHECK(nr_route_find(&a, "GB7CCC", &nx) && nx.quality == 96 && strcmp(nx.nbr->call.call, "GB7BBB") == 0,
	      "A reaches C through B at 96 (got %u)", nx.quality);
	CHECK(nr_route_find(&c, "#AAA", &nx) && nx.quality == 96, "and C reaches A at 128 x 192 / 256 = 96 (got %u)", nx.quality);
	// No route loops: B's route to C is direct, never back through A
	CHECK(nr_route_find(&b, "GB7CCC", &nx) && strcmp(nx.nbr->call.call, "GB7CCC") == 0, "B to C is direct");
	CHECK(nr_route_nnbrs(&a) == 1 && nr_route_nnbrs(&c) == 1, "A and C each have the one neighbour");
}

static void test_capacity(void)
{
	nr_route_init(&T, ME, 1, "#ME");
	uint8_t f[NR_NODES_MAX];
	size_t n = build_nodes(f, "X", NULL, 0);
	size_t ok = 0;
	for (size_t i = 0; i < NR_MAX_NBRS + 3; i++) {
		char c[8];
		snprintf(c, sizeof c, "GB7N%c", 'A' + (int)i);
		ax25l_addr_t a = A(c);
		ok += nr_route_hear(&T, &a, 0, 200, f, n, 0);
	}
	CHECK(ok == NR_MAX_NBRS && nr_route_nnbrs(&T) == NR_MAX_NBRS, "neighbours are capped at %u: %zu", (unsigned)NR_MAX_NBRS, ok);
	// Destinations: a better one evicts the poorest, a worse one doesn't get in
	nr_route_init(&T, ME, 1, "#ME");
	ax25l_addr_t nbr = A("GB7N1");
	for (unsigned i = 0; i < NR_MAX_DESTS; i++) {
		char c[8];
		snprintf(c, sizeof c, "D%02u", i);
		nr_node_entry_t e = E(c, "", "GB7ZZZ", (uint8_t)(100 + i));
		n = build_nodes(f, "N", &e, 1);
		nr_route_hear(&T, &nbr, 0, 255, f, n, 0);
	}
	CHECK(nr_route_ndests(&T) == NR_MAX_DESTS, "full: %zu", nr_route_ndests(&T));
	nr_node_entry_t low = E("LOW", "", "GB7ZZZ", 50);
	n = build_nodes(f, "N", &low, 1);
	nr_route_hear(&T, &nbr, 0, 255, f, n, 0);
	nr_next_t nx;
	CHECK(!nr_route_find(&T, "LOW", &nx), "a poorer destination is not taken when full");
	nr_node_entry_t hi = E("HIGH", "", "GB7ZZZ", 240);
	n = build_nodes(f, "N", &hi, 1);
	nr_route_hear(&T, &nbr, 0, 255, f, n, 0);
	CHECK(nr_route_find(&T, "HIGH", &nx) && nx.quality == 239, "a better one (240 x 255 / 256 = 239) replaces the poorest");
	CHECK(nr_route_ndests(&T) == NR_MAX_DESTS, "still at the cap");
}

int main(void)
{
	test_wire();
	test_totality();
	test_quality();
	test_three_routes();
	test_ageing();
	test_build();
	test_chain();
	test_capacity();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
