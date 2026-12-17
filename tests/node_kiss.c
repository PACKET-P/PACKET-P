// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The tiny NET/ROM node (src/pkt/pkt_node.c) behind a KISS-over-TCP server in real time (LinBPQ's KISS TCP client
// connects to it), for tests/node_bpq.py. One line of status per second on stdout; "dump" on stdin prints the table.
//   node_kiss PORT CALL[-n] ALIAS [nodes_interval_s [inp3]]
#define _POSIX_C_SOURCE 200809L
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "pkt_node.h"

static int cl = -1;
static pkt_node_t node;

static uint32_t ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u) + 1000u;
}

static void tx(uint8_t port, const uint8_t *f, size_t n, void *ctx)
{
	(void)port;
	(void)ctx;
	uint8_t out[2 * AX25_LINK_FRAME_MAX + 8];
	size_t k = 0;
	out[k++] = 0xC0;
	out[k++] = 0x00;
	for (size_t i = 0; i < n; i++) {
		if (f[i] == 0xC0) {
			out[k++] = 0xDB;
			out[k++] = 0xDC;
		} else if (f[i] == 0xDB) {
			out[k++] = 0xDB;
			out[k++] = 0xDD;
		} else {
			out[k++] = f[i];
		}
	}
	out[k++] = 0xC0;
	if (cl >= 0 && write(cl, out, k) < 0)
		perror("write");
}

static const pkt_node_ops_t ops = { tx };

static void dump(void)
{
	printf("TABLE neighbours=%zu destinations=%zu heard=%u sent=%u fwd=%u dropped=%u noroute=%u\n",
	       nr_route_nnbrs(&node.rt), nr_route_ndests(&node.rt), node.nodes_heard, node.nodes_sent, node.fwd, node.dropped,
	       node.no_route);
#ifdef PKT_NODE_DEBUG
	printf("LAST-NOROUTE");
	for (unsigned i = 0; i < node.dbg_nr_n; i++)
		printf(" %02X", node.dbg_nr[i]);
	printf("\nLAST-BADRIF");
	for (unsigned i = 0; i < node.dbg_rif_n; i++)
		printf(" %02X", node.dbg_rif[i]);
	printf("\n");
#endif
	printf("INP3 probes_sent=%u probes_back=%u rifs_in=%u rifs_out=%u\n", node.probes_sent, node.probes_back, node.rifs_in,
	       node.rifs_out);
	for (size_t i = 0; i < NR_MAX_NBRS; i++) {
		const nr_nbr_t *b = &node.rt.nbr[i];
		char c[10];
		if (!b->used)
			continue;
		ax25l_addr_text(&b->call, c);
		printf("NBR %s inp=%d up=%d sntt_ms=%u\n", c, b->inp, b->inp_up, b->sntt_ms);
	}
	for (size_t i = 0; i < NR_I3_ROUTES; i++) {
		const nr_i3route_t *r = &node.rt.i3[i];
		char c[10], v[10];
		if (!r->used)
			continue;
		ax25l_addr_text(&node.rt.dest[r->dest].call, c);
		ax25l_addr_text(&node.rt.nbr[r->nbr].call, v);
		printf("I3 %s:%s tt=%u hops=%u via %s\n", node.rt.dest[r->dest].alias.s, c, nr_route_tt(&node.rt, r), r->hops, v);
	}
	for (size_t i = 0; i < NR_MAX_DESTS; i++) {
		const nr_dest_t *d = &node.rt.dest[i];
		if (!d->used || !d->r[0].used)
			continue;
		char c[10], v[10];
		ax25l_addr_text(&d->call, c);
		ax25l_addr_text(&node.rt.nbr[d->r[0].nbr].call, v);
		printf("DEST %s:%s q=%u obs=%u via %s\n", d->alias.s, c, d->r[0].quality, d->r[0].obs, v);
	}
	fflush(stdout);
}

int main(int argc, char **argv)
{
	if (argc < 4)
		return 2;
	ax25l_addr_t me;
	if (!ax25l_addr_parse(argv[2], &me))
		return 2;
	pkt_node_init(&node, &ops, NULL, me.call, me.ssid, argv[3], ms());
	node.banner = "Welcome to the DM-32 node\r";
	node.nodes_first_ms = 3000;
	node.nodes_at = (ms() + node.nodes_first_ms) | 1u;
	node.nodes_interval_ms = (argc > 4 ? (uint32_t)atoi(argv[4]) : 60u) * 1000u;
	node.circs.t1_ms = 15000;
	if (argc > 5 && strcmp(argv[5], "inp3") == 0) {
		node.inp3 = true;
		node.l3rtt_interval_ms = 20000;
	}
	int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[1])),
				 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	if (bind(ls, (struct sockaddr *)&a, sizeof a) < 0 || listen(ls, 1) < 0) {
		perror("listen");
		return 1;
	}
	printf("LISTENING\n");
	fflush(stdout);
	uint8_t frame[AX25_LINK_FRAME_MAX + 8];
	size_t fn = 0;
	bool esc = false, in = false;
	char line[128];
	size_t ln = 0;
	for (;;) {
		struct pollfd p[3] = { { 0, POLLIN, 0 }, { ls, POLLIN, 0 }, { cl, POLLIN, 0 } };
		poll(p, cl >= 0 ? 3 : 2, 20);
		if (p[1].revents & POLLIN) {
			int c = accept(ls, NULL, NULL);
			if (c >= 0) {
				if (cl >= 0)
					close(cl);
				cl = c;
				printf("KISS CLIENT\n");
				fflush(stdout);
			}
		}
		if (cl >= 0 && (p[2].revents & (POLLIN | POLLHUP))) {
			uint8_t buf[1024];
			ssize_t n = read(cl, buf, sizeof buf);
			if (n <= 0) {
				close(cl);
				cl = -1;
			}
			for (ssize_t i = 0; i < n; i++) {
				uint8_t b = buf[i];
				if (b == 0xC0) {
					if (in && fn > 1 && (frame[0] & 0x0F) == 0)
						pkt_node_rx(&node, 0, frame + 1, fn - 1, ms());
					in = true;
					fn = 0;
					esc = false;
				} else if (in && fn < sizeof frame) {
					if (esc) {
						frame[fn++] = b == 0xDC ? 0xC0 : b == 0xDD ? 0xDB : b;
						esc = false;
					} else if (b == 0xDB) {
						esc = true;
					} else {
						frame[fn++] = b;
					}
				}
			}
		}
		if (p[0].revents & POLLIN) {
			char c;
			while (read(0, &c, 1) == 1) {
				if (c == '\n' || ln + 1 >= sizeof line) {
					line[ln] = 0;
					ln = 0;
					if (strcmp(line, "dump") == 0)
						dump();
					else if (strcmp(line, "quit") == 0)
						return 0;
					break;
				}
				line[ln++] = c;
			}
		}
		pkt_node_tick(&node, ms());
	}
}
