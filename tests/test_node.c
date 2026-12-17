// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The tiny NET/ROM node (src/pkt/pkt_node.c): four nodes in a line, users and a listening station on a simulated
// channel (each station hears only its neighbours), driven through its real commands.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_node.h"

static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t now, rs = 5;
static unsigned loss_pct;
static uint32_t rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 16; }

// ---- entities: nodes 0-3 in a line, then stations ----
enum { NNODES = 4, U = 4, L0 = 5, L3 = 6, NENT = 7 };
static bool adj[NENT][NENT];

typedef struct {
	ax25_link_t l;
	char out[8192];
	size_t out_n;
	bool up, accept_seen;
	int ev[8], nev;
	uint8_t bin[8192];	// raw bytes received (the listener side of a bridge)
	size_t bin_n;
} station_t;

static pkt_node_t node[NNODES];
static station_t st[NENT];

#define QMAX 512
typedef struct { uint8_t f[600]; size_t n; int to; uint32_t at; } pkt_t;
static pkt_t q[QMAX];
static int qn;
static bool blocked[NENT][NENT];	// a cut link

static void air(int from, const uint8_t *f, size_t n)
{
	for (int to = 0; to < NENT; to++) {
		if (!adj[from][to] || blocked[from][to] || qn >= QMAX)
			continue;
		if (loss_pct && rnd() % 100u < loss_pct)
			continue;
		memcpy(q[qn].f, f, n);
		q[qn].n = n;
		q[qn].to = to;
		q[qn].at = now + 60;
		qn++;
	}
}

static void node_tx(uint8_t port, const uint8_t *f, size_t n, void *ctx)
{
	(void)port;
	air((int)(intptr_t)ctx, f, n);
}
static const pkt_node_ops_t nops = { node_tx };

static void st_send(const uint8_t *f, size_t n, void *ctx) { air((int)(intptr_t)ctx, f, n); }
static void st_deliver(const uint8_t *d, size_t n, void *ctx)
{
	station_t *s = &st[(intptr_t)ctx];
	for (size_t i = 0; i < n && s->out_n + 1 < sizeof s->out; i++)
		s->out[s->out_n++] = (char)d[i];
	s->out[s->out_n] = '\0';
	if (s->bin_n + n <= sizeof s->bin) {
		memcpy(s->bin + s->bin_n, d, n);
		s->bin_n += n;
	}
}
static void st_event(ax25_event_t e, void *ctx)
{
	station_t *s = &st[(intptr_t)ctx];
	if (s->nev < 8)
		s->ev[s->nev++] = e;
	if (e == AX25_EV_CONNECTED)
		s->up = true;
	if (e == AX25_EV_DISCONNECTED || e == AX25_EV_FAILED || e == AX25_EV_BUSY)
		s->up = false;
}
static const ax25_link_ops_t sops = { st_send, st_deliver, st_event };

static const char *const NCALL[NNODES] = { "GB7AAA", "GB7BBB", "GB7CCC", "GB7DDD" };
static const char *const NALIAS[NNODES] = { "#AAA", "#BBB", "#CCC", "#DDD" };

static void setup(void)
{
	memset(adj, 0, sizeof adj);
	memset(blocked, 0, sizeof blocked);
	memset(st, 0, sizeof st);
	memset(q, 0, sizeof q);
	qn = 0;
	now = 10000;
	rs = 5;
	loss_pct = 0;
	for (int i = 0; i < NNODES - 1; i++)
		adj[i][i + 1] = adj[i + 1][i] = true;
	adj[U][0] = adj[0][U] = true;
	adj[L0][0] = adj[0][L0] = true;
	adj[L3][3] = adj[3][L3] = true;
	for (int i = 0; i < NNODES; i++) {
		pkt_node_init(&node[i], &nops, (void *)(intptr_t)i, NCALL[i], 0, NALIAS[i], now);
		node[i].nodes_first_ms = 500 + (uint32_t)i * 700u;
		node[i].nodes_at = (now + node[i].nodes_first_ms) | 1u;
		node[i].nodes_interval_ms = 6000;
		node[i].circs.t1_ms = 4000;
		node[i].circs.t2_ms = 300;
		node[i].banner = "Welcome\r";
	}
	const char *sc[3] = { "G0USR-2", "G0LST", "G0LS2" };
	int si[3] = { U, L0, L3 };
	for (int i = 0; i < 3; i++) {
		char c[8];
		strcpy(c, sc[i]);
		char *dash = strchr(c, '-');
		uint8_t ssid = 0;
		if (dash) {
			ssid = (uint8_t)atoi(dash + 1);
			*dash = 0;
		}
		ax25_link_init(&st[si[i]].l, &sops, (void *)(intptr_t)si[i], c, ssid);
		st[si[i]].l.accept = si[i] != U;
	}
}

static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 20) {
		now += 20;
		for (int k = 0; k < qn; k++) {
			if ((int32_t)(now - q[k].at) < 0)
				continue;
			pkt_t p = q[k];
			memmove(&q[k], &q[k + 1], sizeof(q[0]) * (size_t)(qn - k - 1));
			qn--;
			k--;
			if (p.to < NNODES)
				pkt_node_rx(&node[p.to], 0, p.f, p.n, now);
			else
				ax25_link_rx(&st[p.to].l, p.f, p.n, now);
		}
		for (int i = 0; i < NNODES; i++)
			pkt_node_tick(&node[i], now);
		for (int i = NNODES; i < NENT; i++)
			ax25_link_tick(&st[i].l, now);
	}
}

static void say(int s, const char *t)
{
	CHECK(ax25_link_send(&st[s].l, (const uint8_t *)t, strlen(t), now), "user could not send");
}
static void clear(int s) { st[s].out_n = 0; st[s].out[0] = 0; st[s].bin_n = 0; }
static bool saw(int s, const char *t) { return strstr(st[s].out, t) != NULL; }

static void converge(void)
{
	run(40000);
}

static void test_nodes(void)
{
	setup();
	converge();
	nr_next_t nx;
	CHECK(nr_route_find(&node[0].rt, "GB7BBB", &nx) && nx.quality == 192, "A hears B at 192");
	CHECK(nr_route_find(&node[0].rt, "GB7CCC", &nx) && nx.quality == 144 && strcmp(nx.nbr->call.call, "GB7BBB") == 0,
	      "A reaches C through B at 144: %u", nx.quality);
	CHECK(nr_route_find(&node[0].rt, "#DDD", &nx) && nx.quality == 108, "A reaches D at 108 (192 x 144 x 192 / 256 / 256 -> 108): %u", nx.quality);
	CHECK(nr_route_find(&node[3].rt, "#AAA", &nx) && nx.quality == 108, "and D reaches A at 108: %u", nx.quality);
	CHECK(node[1].nodes_heard > 3, "B heard broadcasts");
	CHECK(nr_route_nnbrs(&node[1].rt) == 2 && nr_route_nnbrs(&node[0].rt) == 1, "neighbours: B two, A one");
}

static void test_commands(void)
{
	setup();
	converge();
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(1500);
	CHECK(st[U].up, "user connected");
	CHECK(saw(U, "Welcome") && saw(U, "#AAA:GB7AAA} "), "banner and prompt: [%s]", st[U].out);
	CHECK(nr_route_nnbrs(&node[0].rt) == 1, "the user is not a neighbour");

	clear(U);
	say(U, "?\r");
	run(1500);
	CHECK(saw(U, "? N P C B"), "help: [%s]", st[U].out);
	clear(U);
	say(U, "n\r");
	run(1500);
	CHECK(saw(U, "#BBB:GB7BBB") && saw(U, "#CCC:GB7CCC") && saw(U, "#DDD:GB7DDD"), "N lists the nodes: [%s]", st[U].out);
	clear(U);
	say(U, "N #ddd\r");
	run(1500);
	CHECK(saw(U, "#DDD:GB7DDD\r") && saw(U, " 108 ") && saw(U, "GB7BBB"), "N <name>: [%s]", st[U].out);
	clear(U);
	say(U, "N #NOPE\r");
	run(1500);
	CHECK(saw(U, "No such node"), "unknown node");
	clear(U);
	say(U, "P\r");
	run(1500);
	CHECK(saw(U, "1 Radio (1 neighbours)"), "ports: [%s]", st[U].out);
	clear(U);
	say(U, "C #NOPE\r");
	run(1500);
	CHECK(saw(U, "No route"), "C to an unknown node: [%s]", st[U].out);
	clear(U);
	say(U, "C\r");
	run(1500);
	CHECK(saw(U, "Usage"), "C alone");
	clear(U);
	say(U, "C 9 G0XXX\r");
	run(1500);
	CHECK(saw(U, "No such port"), "bad port");
	say(U, "B\r");
	run(6000);
	CHECK(!st[U].up, "bye disconnects");
	CHECK(saw(U, "73"), "73");
}

// Through three interlinks to D, where D's own commands answer, then onward from D to a station beside D
static void test_circuit(void)
{
	setup();
	converge();
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(1500);
	clear(U);
	say(U, "C #DDD\r");
	run(20000);
	CHECK(saw(U, "Trying #DDD") && saw(U, "*** Connected to #DDD"), "connected across the network: [%s]", st[U].out);
	CHECK(node[1].fwd > 0 && node[2].fwd > 0, "B and C forwarded: %u %u", node[1].fwd, node[2].fwd);
	CHECK(nr_circ_active(&node[0].circs) == 1 && nr_circ_active(&node[3].circs) == 1, "a circuit at each end");
	// The far end answers: D's prompt (greeting arrives with its banner)
	CHECK(saw(U, "#DDD:GB7DDD} "), "D's prompt: [%s]", st[U].out);
	clear(U);
	say(U, "P\r");
	run(15000);
	CHECK(saw(U, "1 Radio (1 neighbours)") || saw(U, "1 Radio (2 neighbours)"), "D answered P: [%s]", st[U].out);
	clear(U);
	say(U, "N\r");
	run(15000);
	CHECK(saw(U, "#AAA:GB7AAA"), "D's node list has A: [%s]", st[U].out);

	// From D, on to the station L3 beside it: the user's bytes now go user - A - B - C - D - listener
	clear(U);
	clear(L3);
	say(U, "C 1 G0LS2\r");
	run(15000);
	CHECK(saw(U, "*** Connected to G0LS2"), "D connected to its neighbour station: [%s]", st[U].out);
	CHECK(st[L3].up, "the listener is up");
	uint8_t data[1500];
	for (size_t i = 0; i < sizeof data; i++)
		data[i] = (uint8_t)('a' + (i % 23u));
	size_t sent = 0;
	for (int t = 0; t < 200 && sent < sizeof data; t++) {
		size_t chunk = sizeof data - sent < 100 ? sizeof data - sent : 100;
		if (ax25_link_send(&st[U].l, data + sent, chunk, now))
			sent += chunk;
		run(500);
	}
	run(30000);
	CHECK(st[L3].bin_n == sizeof data && memcmp(st[L3].bin, data, sizeof data) == 0, "user's 1500 bytes reached the listener intact: %zu", st[L3].bin_n);
	// And back
	clear(U);
	size_t back = 0;
	for (int t = 0; t < 200 && back < sizeof data; t++) {
		size_t chunk = sizeof data - back < 100 ? sizeof data - back : 100;
		if (ax25_link_send(&st[L3].l, data + back, chunk, now))
			back += chunk;
		run(500);
	}
	run(30000);
	CHECK(st[U].bin_n == sizeof data && memcmp(st[U].bin, data, sizeof data) == 0, "and 1500 bytes back to the user: %zu", st[U].bin_n);
	// The listener hangs up: the user is told, by D's chain, and is back at D's commands
	clear(U);
	ax25_link_disconnect(&st[L3].l, now);
	run(20000);
	CHECK(saw(U, "*** Disconnected from G0LS2") && saw(U, "#DDD:GB7DDD} "), "told, back at D: [%s]", st[U].out);
	// B at D ends the circuit; the user is back at A
	clear(U);
	say(U, "B\r");
	run(30000);
	CHECK(saw(U, "73") && saw(U, "*** Disconnected from #DDD") && saw(U, "#AAA:GB7AAA} "), "back at A: [%s]", st[U].out);
	CHECK(nr_circ_active(&node[0].circs) == 0 && nr_circ_active(&node[3].circs) == 0, "circuits released");
}

static void test_direct(void)
{
	setup();
	converge();
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(1500);
	clear(U);
	say(U, "C 1 G0LST\r");
	run(5000);
	CHECK(saw(U, "*** Connected to G0LST") && st[L0].up, "direct connect: [%s]", st[U].out);
	clear(L0);
	say(U, "hello listener\r");
	run(5000);
	CHECK(strstr(st[L0].out, "hello listener\r") != NULL, "bytes reach it: [%s]", st[L0].out);
	clear(U);
	ax25_link_send(&st[L0].l, (const uint8_t *)"hi user\r", 8, now);
	run(5000);
	CHECK(saw(U, "hi user"), "and back: [%s]", st[U].out);
	// The user leaves: the far link is released too
	ax25_link_disconnect(&st[U].l, now);
	run(10000);
	CHECK(!st[L0].up, "far end hung up when the user did");
	CHECK(ax25_pool_free(&node[0].pool) == NODE_LINKS, "every link slot free again: %u", ax25_pool_free(&node[0].pool));

	// A station that isn't there: failure message, back at the node
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(1500);
	clear(U);
	say(U, "C 1 G0NONE\r");
	run(120000);
	CHECK(saw(U, "*** Failure with G0NONE") && saw(U, "#AAA:GB7AAA} "), "no answer: [%s]", st[U].out);
}

static void test_limits(void)
{
	setup();
	converge();
	// Users beyond the link slots get DM
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(1500);
	CHECK(st[U].up, "one user in");
	// Fill the node's other slots with outbound links to the listener's address won't work; use refused count instead
	for (unsigned i = 0; i < NODE_LINKS; i++)
		ax25_pool_connect(&node[0].pool, "G0ZZ", (uint8_t)i, NULL, 0, now);
	CHECK(ax25_pool_free(&node[0].pool) == 0, "node full");
	ax25_link_connect(&st[L0].l, "GB7AAA", 0, NULL, 0, now);
	run(3000);
	CHECK(!st[L0].up && node[0].pool.refused >= 1, "a full node answers DM");
}

static void test_loss(void)
{
	setup();
	loss_pct = 8;
	run(120000);
	nr_next_t nx;
	CHECK(nr_route_find(&node[0].rt, "#DDD", &nx), "even with 8%% loss, A learns of D");
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	for (int i = 0; i < 100 && !st[U].up; i++)
		run(1000);
	run(5000);
	clear(U);
	say(U, "C #DDD\r");
	run(180000);
	CHECK(saw(U, "*** Connected to #DDD"), "connected across a lossy network: [%s]", st[U].out);
}

static void test_cut(void)
{
	setup();
	converge();
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(1500);
	say(U, "C #DDD\r");
	run(20000);
	CHECK(saw(U, "*** Connected to #DDD"), "up");
	// The middle goes away: the circuit dies by its own timers, the user is told and is back at A
	blocked[1][2] = blocked[2][1] = true;
	clear(U);
	say(U, "P\r");
	run(300000);
	CHECK(saw(U, "*** Disconnected from #DDD") && saw(U, "#AAA:GB7AAA} "), "cut path: user told and back at A: [%s]", st[U].out);
}

// INP3 on every node: probes, smoothed times, time routes across the line, circuits routed by time, a cut withdrawing them
static void dump_inp(void)
{
	for (int i = 0; i < NNODES; i++) {
		printf("node %d: nodes_heard %u no_route %u dropped %u pend %u |", i, node[i].nodes_heard, node[i].no_route, node[i].dropped, node[i].pend_n);
		for (unsigned k = 0; k < NODE_LINKS; k++) {
			const ax25_link_t *l = &node[i].slot[k].l;
			printf(" L%u st%d role%d %s", k, l->state, node[i].role[k], l->state ? l->peer.call : "-");
		}
		printf("\n   nbrs:");
		for (size_t k = 0; k < NR_MAX_NBRS; k++)
			if (node[i].rt.nbr[k].used)
				printf(" %s(inp%d up%d sntt%u state%d out%d)", node[i].rt.nbr[k].call.call, node[i].rt.nbr[k].inp, node[i].rt.nbr[k].inp_up,
				       node[i].rt.nbr[k].sntt_ms, node[i].inp[k].state, node[i].inp[k].outstanding);
		printf("\n");
	}
}

static void test_inp3(void)
{
	setup();
	for (int i = 0; i < NNODES; i++) {
		node[i].inp3 = true;
		node[i].l3rtt_interval_ms = 20000;
	}
	run(180000);
	if (getenv("DUMP"))
		dump_inp();
	for (int i = 0; i < NNODES; i++) {
		unsigned up = 0;
		for (int k = 0; k < (int)NR_MAX_NBRS; k++)
			up += node[i].rt.nbr[k].used && node[i].rt.nbr[k].inp_up;
		unsigned want = (i == 0 || i == NNODES - 1) ? 1u : 2u;
		CHECK(up == want, "node %d: %u neighbours measured (want %u); probes %u back %u rifs in %u out %u", i, up, want,
		      node[i].probes_sent, node[i].probes_back, node[i].rifs_in, node[i].rifs_out);
	}
	nr_next_t nx;
	CHECK(nr_route_find(&node[0].rt, "#DDD", &nx) && nx.tt > 0 && nx.quality == 0 && strcmp(nx.nbr->call.call, "GB7BBB") == 0,
	      "A reaches D by time, through B (tt %u)", nx.tt);
	uint16_t ttb = 0, ttc = 0, ttd = 0;
	CHECK(nr_route_find(&node[0].rt, "#BBB", &nx), "A to B");
	ttb = nx.tt;
	CHECK(nr_route_find(&node[0].rt, "#CCC", &nx), "A to C");
	ttc = nx.tt;
	CHECK(nr_route_find(&node[0].rt, "#DDD", &nx), "A to D");
	ttd = nx.tt;
	CHECK(ttb > 0 && ttc > ttb && ttd > ttc, "times grow with distance: %u < %u < %u", ttb, ttc, ttd);
	CHECK(nr_route_find(&node[0].rt, "#DDD", &nx) && nx.dest->alias.s[0] == '#', "the alias came with the RIP");
	// Hops from the table
	bool hops3 = false;
	for (size_t k = 0; k < NR_I3_ROUTES; k++)
		if (node[0].rt.i3[k].used && strcmp(node[0].rt.dest[node[0].rt.i3[k].dest].call.call, "GB7DDD") == 0)
			hops3 = node[0].rt.i3[k].hops == 3;
	CHECK(hops3, "D is 3 hops from A");

	// A user connects across it, routed by time
	ax25_link_connect(&st[U].l, "GB7AAA", 0, NULL, 0, now);
	run(3000);
	clear(U);
	say(U, "C #DDD\r");
	run(30000);
	CHECK(saw(U, "*** Connected to #DDD") && saw(U, "#DDD:GB7DDD} "), "a circuit across, by time: [%s]", st[U].out);
	say(U, "B\r");
	run(30000);

	// The path is cut between C and D: C's link to D fails, and the news reaches A as the horizon
	blocked[2][3] = blocked[3][2] = true;
	run(600000);
	CHECK(!nr_route_find(&node[0].rt, "#DDD", &nx) || nx.tt == 0, "after the cut, A has no time route to D");
	CHECK(!nr_route_find(&node[1].rt, "#DDD", &nx) || nx.tt == 0, "nor has B");
	CHECK(nr_route_find(&node[0].rt, "#CCC", &nx) && nx.tt > 0, "but C is still there");
}

int main(void)
{
	test_nodes();
	test_commands();
	test_circuit();
	test_direct();
	test_limits();
	test_loss();
	test_cut();
	test_inp3();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
