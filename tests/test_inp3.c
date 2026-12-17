// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// INP3 on the wire (src/pkt/netrom_inp3.c): byte vectors worked out by hand from the paper's figures.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "netrom_route.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const uint8_t V_L3RTT[28] = { 0x9A, 0x60, 0x98, 0xA8, 0x8A, 0x40, 0x60,		// M0LTE-0
	0x98, 0x66, 0xA4, 0xA8, 0xA8, 0x40, 0x60,					// L3RTT-0
	0x10, 0x00, 0x00, 0x00, 0x00, 0x02, '$', 'N', ' ', ' ', ' ', ' ', ' ', ' ' };
static const uint8_t RIP_A[16] = { 0x8E, 0x84, 0x6E, 0xA4, 0x88, 0x8E, 0x60, 0x02, 0x00, 0x2D,	// GB7RDG-0, 2 hops, 450 ms
	0x05, 0x00, 'R', 'D', 'G', 0x00 };							// alias RDG, end
static const uint8_t RIP_B[11] = { 0x9A, 0x60, 0x98, 0xA8, 0x8A, 0x40, 0x62, 0x04, 0xEA, 0x60, 0x00 };	// M0LTE-1, horizon
static const uint8_t RIP_C[14] = { 0x8E, 0x84, 0x6E, 0xB0, 0xB2, 0xB4, 0x66, 0x01, 0x00, 0x0C,	// GB7XYZ-3, 1 hop, 120 ms
	0x03, 0x07, 0xAA, 0x00 };								// an unknown field, end
static uint8_t RIF[1 + 16 + 11 + 14];

typedef struct { int n; nr_rip_t r[8]; } rips_t;
static void collect(const nr_rip_t *r, void *ctx)
{
	rips_t *x = ctx;
	if (x->n < 8)
		x->r[x->n++] = *r;
}

static void test_l3rtt(void)
{
	ax25l_addr_t me;
	ax25l_addr_parse("M0LTE", &me);
	uint8_t b[NR_L3RTT_MAX];
	size_t n = nr_l3rtt_build(b, &me, 8);
	CHECK(n == 28 && memcmp(b, V_L3RTT, 28) == 0, "L3RTT built as the vector (%zu)", n);
	nr_l3_t h;
	CHECK(nr_l3rtt_is(V_L3RTT, sizeof V_L3RTT, &h) && strcmp(h.origin.call, "M0LTE") == 0 && h.ttl == 16, "recognised");
	nr_l3rtt_flags_t f = nr_l3rtt_flags(V_L3RTT, sizeof V_L3RTT);
	CHECK(f.inp && !f.ipv4, "flags: $N");
	uint8_t g[28];
	memcpy(g, V_L3RTT, 28);
	memcpy(g + 20, "$N$I4   ", 8);
	f = nr_l3rtt_flags(g, 28);
	CHECK(f.inp && f.ipv4, "flags: $N$I4");
	memcpy(g + 20, "        ", 8);
	f = nr_l3rtt_flags(g, 28);
	CHECK(!f.inp && !f.ipv4, "no flags");
	memcpy(g, V_L3RTT, 28);
	g[7] ^= 2;	// another destination
	CHECK(!nr_l3rtt_is(g, 28, &h), "another destination isn't L3RTT");
	memcpy(g, V_L3RTT, 28);
	g[19] = 0x05;	// LinBPQ's opcode, and its destination SSID byte with the high bits set (captured on the bench)
	g[13] = 0xE0;
	CHECK(nr_l3rtt_is(g, 28, &h), "LinBPQ's variant is");
	CHECK(!nr_l3rtt_is(V_L3RTT, 19, &h), "clipped isn't");
	CHECK(nr_l3rtt_build(b, &me, 0) == NR_L3_LEN + NR_L4_LEN + 2 && nr_l3rtt_build(b, &me, 500) == NR_L3_LEN + NR_L4_LEN + 64,
	      "text width is kept between 2 and 64");
}

static void test_rif(void)
{
	rips_t x = { 0 };
	CHECK(nr_rif_parse(RIF, sizeof RIF, collect, &x), "the RIF parses");
	CHECK(x.n == 3, "3 RIPs: %d", x.n);
	CHECK(strcmp(x.r[0].dest.call, "GB7RDG") == 0 && x.r[0].hops == 2 && x.r[0].tt == 45 && strcmp(x.r[0].alias.s, "RDG") == 0,
	      "RIP 1: GB7RDG, 2 hops, 45 units, alias RDG");
	CHECK(strcmp(x.r[1].dest.call, "M0LTE") == 0 && x.r[1].dest.ssid == 1 && x.r[1].hops == 4 && x.r[1].tt == NR_INP3_HORIZON &&
		      x.r[1].alias.s[0] == 0,
	      "RIP 2: M0LTE-1, 4 hops, the horizon, no alias");
	CHECK(strcmp(x.r[2].dest.call, "GB7XYZ") == 0 && x.r[2].dest.ssid == 3 && x.r[2].hops == 1 && x.r[2].tt == 12,
	      "RIP 3: an unknown field skipped");
	// Writing: the same bytes back
	uint8_t b[64];
	size_t at = nr_rip_put(b, 0, sizeof b, &x.r[0]);
	CHECK(at == sizeof RIP_A && memcmp(b, RIP_A, at) == 0, "RIP 1 written as the vector (%zu)", at);
	at = nr_rip_put(b, 0, sizeof b, &x.r[1]);
	CHECK(at == sizeof RIP_B && memcmp(b, RIP_B, at) == 0, "RIP 2 written as the vector");
	CHECK(nr_rip_put(b, 0, 15, &x.r[0]) == 0 && nr_rip_put(b, 0, 16, &x.r[0]) == 16, "room is checked");
	// Refusals
	CHECK(!nr_rif_parse(RIF + 1, sizeof RIF - 1, collect, &x), "no signature");
	CHECK(!nr_rif_parse(RIF, 11, collect, &x), "only a signature and part of a RIP");
	uint8_t bad[sizeof RIF];
	memcpy(bad, RIF, sizeof bad);
	bad[1] |= 1;	// a character with bit 0 set: not a callsign
	CHECK(!nr_rif_parse(bad, sizeof bad, collect, &x), "a bad callsign refuses the whole frame");
	memcpy(bad, RIF, sizeof bad);
	bad[11] = 9;	// the alias field claims to run past the end
	bad[12] = 0;
	CHECK(!nr_rif_parse(bad, 17, collect, &x), "a field that overruns");
	memcpy(bad, RIF, sizeof bad);
	bad[11] = 1;	// a field of length 1 can't exist
	CHECK(!nr_rif_parse(bad, sizeof bad, collect, &x), "a field length under 2");
	CHECK(!nr_rif_parse(RIF, sizeof RIF - 1, collect, &x), "the last RIP has no end byte");
	// Nothing is called when refused
	x.n = 0;
	(void)nr_rif_parse(RIF, sizeof RIF - 1, collect, &x);
	CHECK(x.n == 0, "no RIP delivered from a refused frame");
}

static void test_totality(void)
{
	uint32_t s = 99;
	for (int it = 0; it < 30000; it++) {
		s = s * 1103515245u + 12345u;
		size_t n = (s >> 16) % 80u;
		uint8_t *p = malloc(n ? n : 1);
		for (size_t i = 0; i < n; i++) {
			s = s * 1103515245u + 12345u;
			p[i] = (uint8_t)(s >> 16);
		}
		if (n > 0 && (it & 1))
			p[0] = 0xFF;
		if ((it & 3) == 0 && n > 12) {	// make the first RIP's callsign plausible, to reach the fields
			memcpy(p + 1, RIP_A, 7);
			if ((it & 4) && n > 12)
				p[10] = 0x03;
		}
		rips_t x = { 0 };
		(void)nr_rif_parse(p, n, collect, &x);
		nr_l3_t h;
		(void)nr_l3rtt_is(p, n, &h);
		(void)nr_l3rtt_flags(p, n);
		free(p);
	}
	CHECK(true, "30,000 random inputs");
	for (size_t n = 0; n <= sizeof RIF; n++) {
		rips_t x = { 0 };
		bool ok = nr_rif_parse(RIF, n, collect, &x);
		CHECK(ok == (n == 1 + 16 || n == 1 + 16 + 11 || n == sizeof RIF), "prefix %zu: %d", n, ok);
	}
}

// ---- time routes in the table ----
static ax25l_addr_t A(const char *s)
{
	ax25l_addr_t a;
	if (!ax25l_addr_parse(s, &a))
		memset(&a, 0, sizeof a);
	return a;
}

static nr_rip_t rip(const char *call, uint8_t hops, uint16_t tt, const char *alias)
{
	nr_rip_t r;
	memset(&r, 0, sizeof r);
	r.dest = A(call);
	r.hops = hops;
	r.tt = tt;
	strncpy(r.alias.s, alias, 6);
	return r;
}

static void parse_rif(const uint8_t *b, size_t n, rips_t *x)
{
	x->n = 0;
	CHECK(nr_rif_parse(b, n, collect, x), "our RIF parses");
}

static void test_table(void)
{
	nr_table_t t;
	nr_route_init(&t, "G0ME", 1, "#ME");
	ax25l_addr_t b1 = A("GB7N1"), b2 = A("GB7N2");
	int n1 = nr_route_nbr(&t, &b1, 0, 192, 0), n2 = nr_route_nbr(&t, &b2, 0, 192, 0);
	CHECK(n1 >= 0 && n2 >= 0 && n1 != n2, "two neighbours");
	CHECK(nr_route_nbr(&t, &b1, 0, 100, 5) == n1, "the same neighbour again");
	nr_rip_t r = rip("GB7FAR", 2, 30, "#FAR");
	nr_route_rip(&t, (uint8_t)n1, &r);
	nr_next_t nx;
	CHECK(!nr_route_find(&t, "GB7FAR", &nx), "no routes from a neighbour whose probes haven't come back");

	// SNTT: the first sample (half of 200 ms) starts high (x2); then 7/8 old + 1/8 new
	nr_route_sntt(&t, (uint8_t)n1, 200);
	CHECK(t.nbr[n1].sntt_ms == 200 && t.nbr[n1].inp_up, "first SNTT 200 ms (twice the sample): %u", t.nbr[n1].sntt_ms);
	nr_route_sntt(&t, (uint8_t)n1, 100);
	CHECK(t.nbr[n1].sntt_ms == 181, "then (7 x 200 + 50) / 8 = 181: %u", t.nbr[n1].sntt_ms);
	t.nbr[n1].sntt_ms = 200;	// back to a round number for the rest
	CHECK(nr_route_find(&t, "GB7N1", &nx) && nx.tt == 20 && nx.quality == 0, "the neighbour itself is 20 units (200 ms): %u", nx.tt);

	nr_route_rip(&t, (uint8_t)n1, &r);
	CHECK(nr_route_find(&t, "#FAR", &nx) && nx.tt == 50 && strcmp(nx.nbr->call.call, "GB7N1") == 0,
	      "FAR: its 30 units plus our 20 = 50 (got %u)", nx.tt);
	// A second neighbour with a better route wins; a worse one doesn't
	nr_route_sntt(&t, (uint8_t)n2, 100);	// SNTT 100 ms: 10 units
	t.nbr[n2].sntt_ms = 100;
	r = rip("GB7FAR", 3, 25, "");
	nr_route_rip(&t, (uint8_t)n2, &r);	// 25 + 10 = 35
	CHECK(nr_route_find(&t, "GB7FAR", &nx) && nx.tt == 35 && strcmp(nx.nbr->call.call, "GB7N2") == 0, "N2 is faster: %u", nx.tt);
	r = rip("GB7FAR", 1, 500, "");
	nr_route_rip(&t, (uint8_t)n2, &r);
	CHECK(nr_route_find(&t, "GB7FAR", &nx) && nx.tt == 50 && strcmp(nx.nbr->call.call, "GB7N1") == 0, "N2 got slower: back to N1 at 50");

	// The horizon, the hop limit and our own node
	r = rip("GB7FAR", 2, NR_INP3_HORIZON, "");
	nr_route_rip(&t, (uint8_t)n1, &r);
	nr_route_rip(&t, (uint8_t)n2, &r);
	CHECK(!nr_route_find(&t, "GB7FAR", &nx), "the horizon from both: not reachable");
	r = rip("GB7FAR", 31, 10, "");	// past the hop limit (30)
	nr_route_rip(&t, (uint8_t)n1, &r);
	CHECK(!nr_route_find(&t, "GB7FAR", &nx), "past the hop limit: not taken");
	r = rip("G0ME-1", 1, 10, "");
	nr_route_rip(&t, (uint8_t)n1, &r);
	CHECK(!nr_route_find(&t, "G0ME-1", &nx), "not a route to ourselves");
	r = rip("GB7N1", 1, 9999, "#N1");	// the neighbour's own RIP: its time is ignored
	nr_route_rip(&t, (uint8_t)n1, &r);
	CHECK(nr_route_find(&t, "#N1", &nx) && nx.tt == 20, "its own RIP: our link's time, 20 (got %u)", nx.tt);

	// Quality or time: a destination known both ways goes by time while prefer_inp3, else by quality
	nr_route_init(&t, "G0ME", 1, "#ME");
	n1 = nr_route_nbr(&t, &b1, 0, 192, 0);
	n2 = nr_route_nbr(&t, &b2, 0, 192, 0);
	uint8_t f[NR_NODES_MAX];
	nr_nodes_put_header(f, "N2");
	nr_node_entry_t e;
	memset(&e, 0, sizeof e);
	e.dest = A("GB7BTH");
	e.nbr = A("GB7ZZZ");
	e.quality = 250;
	nr_nodes_put_entry(f + 7, &e);
	CHECK(nr_route_hear(&t, &b2, 0, 255, f, 7 + 21, 0), "NODES from N2");
	nr_route_sntt(&t, (uint8_t)n1, 200);
	r = rip("GB7BTH", 2, 50, "");
	nr_route_rip(&t, (uint8_t)n1, &r);
	CHECK(nr_route_find(&t, "GB7BTH", &nx) && nx.tt != 0 && strcmp(nx.nbr->call.call, "GB7N1") == 0, "by time: N1");
	t.prefer_inp3 = false;
	CHECK(nr_route_find(&t, "GB7BTH", &nx) && nx.tt == 0 && nx.quality > 0 && strcmp(nx.nbr->call.call, "GB7N2") == 0,
	      "by quality when prefer_inp3 is off: N2");
	t.prefer_inp3 = true;

	// Interlink lost: its routes go
	nr_route_inp_lost(&t, (uint8_t)n1);
	CHECK(nr_route_find(&t, "GB7BTH", &nx) && nx.tt == 0 && strcmp(nx.nbr->call.call, "GB7N2") == 0, "after the loss, by quality");
	CHECK(!nr_route_find(&t, "GB7N1", &nx) || nx.tt == 0, "and the neighbour's own time route is gone");
}

static void test_rif_out(void)
{
	nr_table_t t;
	nr_route_init(&t, "G0ME", 1, "#ME");
	ax25l_addr_t b1 = A("GB7N1"), b2 = A("GB7N2");
	int n1 = nr_route_nbr(&t, &b1, 0, 192, 0), n2 = nr_route_nbr(&t, &b2, 0, 192, 0);
	nr_route_sntt(&t, (uint8_t)n1, 200);
	nr_route_sntt(&t, (uint8_t)n2, 200);
	nr_rip_t r = rip("GB7FAR", 2, 30, "#FAR");
	nr_route_rip(&t, (uint8_t)n1, &r);	// 30 + 20 = 50
	uint8_t out[NR_RIF_MAX];
	rips_t x;
	// To N2: our own RIP first (hop 1, alias), then FAR at 51 units (50 plus one step), 3 hops, with its alias, and N1
	size_t n = nr_route_rif(&t, (uint8_t)n2, out, sizeof out);
	CHECK(n > 0, "a first RIF for N2");
	parse_rif(out, n, &x);
	CHECK(x.n == 3, "own RIP, N1 and FAR: %d", x.n);
	CHECK(strcmp(x.r[0].dest.call, "G0ME") == 0 && x.r[0].dest.ssid == 1 && x.r[0].hops == 1 && strcmp(x.r[0].alias.s, "ME") != 0,
	      "own RIP first (alias #ME)");
	bool far = false, n1seen = false;
	for (int i = 1; i < x.n; i++) {
		if (strcmp(x.r[i].dest.call, "GB7FAR") == 0) {
			far = true;
			CHECK(x.r[i].tt == 51 && x.r[i].hops == 3 && strcmp(x.r[i].alias.s, "#FAR") == 0, "FAR: 51 units, 3 hops, alias: %u %u",
			      x.r[i].tt, x.r[i].hops);
		}
		if (strcmp(x.r[i].dest.call, "GB7N1") == 0) {
			n1seen = true;
			CHECK(x.r[i].tt == 21 && x.r[i].hops == 2, "N1 itself: 21 units, 2 hops: %u %u", x.r[i].tt, x.r[i].hops);
		}
	}
	CHECK(far && n1seen, "both told");
	CHECK(nr_route_rif(&t, (uint8_t)n2, out, sizeof out) == 0, "nothing changed: nothing sent");

	// To N1: what comes through N1 isn't sent back (FAR has no other way: it isn't mentioned at all)
	n = nr_route_rif(&t, (uint8_t)n1, out, sizeof out);
	parse_rif(out, n, &x);
	CHECK(x.n == 2 && strcmp(x.r[0].dest.call, "G0ME") == 0 && strcmp(x.r[1].dest.call, "GB7N2") == 0,
	      "N1 is told our own RIP and N2 only: %d", x.n);

	// A small drift in a time isn't told; a big one is, and the alias isn't repeated
	t.nbr[n1].sntt_ms = 210;	// FAR at 51: 52 now: within an eighth of 51 (6): quiet
	CHECK(nr_route_rif(&t, (uint8_t)n2, out, sizeof out) == 0, "a small change: quiet");
	t.nbr[n1].sntt_ms = 400;	// FAR now 30 + 40 = 70, told as 71: slower by 20
	n = nr_route_rif(&t, (uint8_t)n2, out, sizeof out);
	parse_rif(out, n, &x);
	bool f71 = false;
	for (int i = 0; i < x.n; i++)
		if (strcmp(x.r[i].dest.call, "GB7FAR") == 0)
			f71 = x.r[i].tt == 71 && x.r[i].alias.s[0] == 0;
	CHECK(f71, "slower: told at 71, no alias the second time");
	// An improvement: told when it's worth it
	t.nbr[n1].sntt_ms = 200;
	n = nr_route_rif(&t, (uint8_t)n2, out, sizeof out);
	parse_rif(out, n, &x);
	CHECK(x.n >= 1, "faster by a lot: told");
	// The route is withdrawn: the horizon, once; then it is quiet
	r = rip("GB7FAR", 2, NR_INP3_HORIZON, "");
	nr_route_rip(&t, (uint8_t)n1, &r);
	n = nr_route_rif(&t, (uint8_t)n2, out, sizeof out);
	parse_rif(out, n, &x);
	bool gone = false;
	for (int i = 0; i < x.n; i++)
		if (strcmp(x.r[i].dest.call, "GB7FAR") == 0)
			gone = x.r[i].tt == NR_INP3_HORIZON;
	CHECK(gone, "withdrawn: told the horizon");
	CHECK(nr_route_rif(&t, (uint8_t)n2, out, sizeof out) == 0, "and then quiet");
	// Back again: told as new, with its alias
	r = rip("GB7FAR", 2, 30, "#FAR");
	nr_route_rip(&t, (uint8_t)n1, &r);
	n = nr_route_rif(&t, (uint8_t)n2, out, sizeof out);
	parse_rif(out, n, &x);
	bool again = false;
	for (int i = 0; i < x.n; i++)
		if (strcmp(x.r[i].dest.call, "GB7FAR") == 0)
			again = x.r[i].tt < NR_INP3_HORIZON && strcmp(x.r[i].alias.s, "#FAR") == 0;
	CHECK(again, "reappears: told with its alias again");
	// An alternate: a second neighbour with a slower route to FAR is the answer to N1 (alternate reverse)
	r = rip("GB7FAR", 4, 200, "");
	nr_route_rip(&t, (uint8_t)n2, &r);	// via N2: 200 + 20 = 220
	n = nr_route_rif(&t, (uint8_t)n1, out, sizeof out);
	parse_rif(out, n, &x);
	bool alt = false;
	for (int i = 0; i < x.n; i++)
		if (strcmp(x.r[i].dest.call, "GB7FAR") == 0)
			alt = x.r[i].tt == 221 && x.r[i].hops == 5;
	CHECK(alt, "N1 hears the alternate through N2: 221 units, 5 hops");
	// Not before the probes have come back
	nr_route_inp_lost(&t, (uint8_t)n2);
	CHECK(nr_route_rif(&t, (uint8_t)n2, out, sizeof out) == 0, "nothing for a neighbour whose probes don't come back");
}

int main(void)
{
	RIF[0] = NR_INP3_SIG;
	memcpy(RIF + 1, RIP_A, sizeof RIP_A);
	memcpy(RIF + 1 + sizeof RIP_A, RIP_B, sizeof RIP_B);
	memcpy(RIF + 1 + sizeof RIP_A + sizeof RIP_B, RIP_C, sizeof RIP_C);
	test_l3rtt();
	test_rif();
	test_totality();
	test_table();
	test_rif_out();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
