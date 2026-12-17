// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The NET/ROM routing table: neighbours, destinations with up to three routes each, quality, obsolescence. Our own
// code from the published behaviour (docs/BORROWED.md). Fixed size, no allocation, no clock of its own.
//
// How it works:
//  - A neighbour is a station heard on a port whose NODES broadcast we took (or one we added): a link quality 0-255
//    belongs to the port.
//  - A route's quality is the quality its neighbour advertised for the destination, times the neighbour's own quality
//    over 256 (rounded). Below min_quality it isn't kept.
//  - Each NODES broadcast heard sets the routes in it to obs_init. nr_route_age (called once per NODES interval, ours)
//    takes one off every route; a route at zero is gone. Routes under obs_min are still used but not advertised.
//  - A destination whose best neighbour is us is not taken (we'd route it back to ourselves).
#ifndef NETROM_ROUTE_H
#define NETROM_ROUTE_H

#include "netrom_inp3.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef NR_MAX_DESTS
#define NR_MAX_DESTS	32u
#endif
#ifndef NR_MAX_NBRS
#define NR_MAX_NBRS	8u
#endif
#define NR_ROUTES	3u

typedef struct {
	bool used;
	ax25l_addr_t call;
	uint8_t port;		// the radio port (0 = the radio) it was heard on
	uint8_t quality;	// of the link
	uint32_t heard_ms;
	// INP3 (netrom_inp3.h)
	bool inp;		// it has said $N: it speaks INP
	bool inp_up;		// one of our probes came back: routes are exchanged with it
	bool own_sent;		// our own RIP has gone to it
	uint16_t sntt_ms;	// smoothed one-way time on the interlink; 0 = not measured
} nr_nbr_t;

typedef struct {
	bool used;
	uint8_t nbr;		// index into the neighbours
	uint8_t quality;
	uint8_t obs;
} nr_route_t;

typedef struct {
	bool used;
	ax25l_addr_t call;
	nr_alias_t alias;
	nr_route_t r[NR_ROUTES];	// best first
} nr_dest_t;

// A route by time (INP3): the route time the neighbour told us (its own, with its propagation penalty) and the hops;
// our target time is that plus the smoothed time to the neighbour (nr_route_tt)
#define NR_I3_ROUTES	(NR_MAX_DESTS * NR_ROUTES)
typedef struct {
	bool used;
	uint8_t dest, nbr;	// indexes
	uint8_t hops;
	uint16_t rt;		// 10 ms
} nr_i3route_t;

typedef struct {
	ax25l_addr_t me;
	nr_alias_t alias;
	bool prefer_inp3;	// route by the lowest target time when there is one (default true)
	uint8_t hop_limit;	// hops past this count as unreachable (default 30)
	uint8_t min_quality;	// routes below this are dropped (default 10)
	uint8_t obs_init;	// (default 6)
	uint8_t obs_min;	// advertised only at or above this (default 4)
	nr_nbr_t nbr[NR_MAX_NBRS];
	nr_dest_t dest[NR_MAX_DESTS];
	nr_i3route_t i3[NR_I3_ROUTES];
	uint16_t sent[NR_MAX_DESTS][NR_MAX_NBRS];	// the time last told each neighbour, per destination: 0 not told, the
						// horizon told it is gone
} nr_table_t;

void nr_route_init(nr_table_t *t, const char *call, uint8_t ssid, const char *alias);

// A NODES info field heard from `from` on `port` at link quality `link_quality`: false when it isn't a NODES frame
// or the neighbour table is full. The sender itself becomes a destination (named by the alias in the frame)
bool nr_route_hear(nr_table_t *t, const ax25l_addr_t *from, uint8_t port, uint8_t link_quality, const uint8_t *info,
		   size_t n, uint32_t now_ms);
// Once per NODES interval: obsolescence down by one; routes at zero go, and neighbours left with none
void nr_route_age(nr_table_t *t);

// The best route to a destination by call or alias ("#KENT" or "GB7XYZ-1"): neighbour and quality
typedef struct {
	const nr_dest_t *dest;
	const nr_nbr_t *nbr;
	uint8_t quality;	// of the route (0 for one known only by time)
	uint16_t tt;		// its target time in 10 ms, 0 when the route is by quality
} nr_next_t;
bool nr_route_find(const nr_table_t *t, const char *name, nr_next_t *out);
bool nr_route_next_hop(const nr_table_t *t, const ax25l_addr_t *dest, nr_next_t *out);

// Our NODES broadcast, a frame at a time: *cursor starts at 0; each call fills out (NR_NODES_MAX bytes) with the next
// frame's info field and returns its length, 0 when all have been sent. The first call always gives a frame (alone
// with the header, when the table has nothing to advertise).
size_t nr_route_nodes(const nr_table_t *t, size_t *cursor, uint8_t *out);

// ---- INP3 ----
// The neighbour entry for a station on a port (made at link_quality when new): its index, or -1 when the table is full
int nr_route_nbr(nr_table_t *t, const ax25l_addr_t *call, uint8_t port, uint8_t link_quality, uint32_t now_ms);
// The neighbour entry for a station on a port, if there is one: its index, or -1
int nr_route_nbr_find(const nr_table_t *t, const ax25l_addr_t *call, uint8_t port);
// Its probe came back after rtt_ms: the smoothed time, and the route to the neighbour itself
void nr_route_sntt(nr_table_t *t, uint8_t nbr, uint32_t rtt_ms);
// A RIP from a neighbour whose probes are coming back (otherwise ignored)
void nr_route_rip(nr_table_t *t, uint8_t nbr, const nr_rip_t *rip);
// A RIF's worth of what has changed for a neighbour since it was last told, with our own RIP first when it hasn't
// had it: the length, or 0 when there is nothing to send. out is cap bytes (NR_RIF_MAX at most)
size_t nr_route_rif(nr_table_t *t, uint8_t nbr, uint8_t *out, size_t cap);
// The interlink to a neighbour is gone: its routes, and what we had told it, are gone
void nr_route_inp_lost(nr_table_t *t, uint8_t nbr);
// Target time of a route by time (10 ms)
uint16_t nr_route_tt(const nr_table_t *t, const nr_i3route_t *r);
// Whether a destination can be reached at all (by quality or by time)
bool nr_route_dest_up(const nr_table_t *t, const nr_dest_t *d);

// Counts, for the Nodes screen and N command
size_t nr_route_ndests(const nr_table_t *t);
size_t nr_route_nnbrs(const nr_table_t *t);

#ifdef __cplusplus
}
#endif

#endif
