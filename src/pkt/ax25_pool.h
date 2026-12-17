// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Several AX.25 links at once (ax25_link.h), all from one address: the link layer of a node, with users connecting to
// it, neighbours' interlinks, and links it opens itself. Portable, no allocation: the caller owns the slots (a static
// array), and the pool is the demultiplexer.
//
//   ax25_pool_init(&p, slots, N, &ops, ctx, "G0ABC", 1)   our address
//   ax25_pool_rx(&p, frame, n, now)                       every frame heard: a link's, or an incoming SABM for a free
//                                                         slot (answered DM when none is free)
//   ax25_pool_connect(&p, "GB7PKT", 0, NULL, 0, now)      a new link out: its slot index, or -1 (none free, or one is
//                                                         already up or coming up to that station)
//   ax25_pool_tick(&p, now)                               every few tens of ms
#ifndef AX25_POOL_H
#define AX25_POOL_H

#include "ax25_link.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ax25_pool;

typedef struct {
	// One frame to send (no FCS), in full
	void (*send)(const uint8_t *frame, size_t n, void *ctx);
	// In-order data from the peer on link i; pid is the I frame's PID (AX25_LINK_PID_NETROM for layer 3)
	void (*deliver)(uint8_t i, uint8_t pid, const uint8_t *data, size_t n, void *ctx);
	void (*event)(uint8_t i, ax25_event_t ev, void *ctx);
} ax25_pool_ops_t;

// A link and what its callbacks need to find the pool again; the caller allocates an array of these
typedef struct {
	ax25_link_t l;
	struct ax25_pool *pool;
	uint8_t index;
} ax25_pool_slot_t;

typedef struct ax25_pool {
	ax25_pool_slot_t *slot;
	uint8_t n;
	const ax25_pool_ops_t *ops;
	void *ctx;
	ax25l_addr_t me;
	bool accept;		// take incoming connections (default true); false answers DM to all of them
	ax25_link_ops_t link_ops;
	uint32_t refused;	// incoming connections answered DM for lack of a slot
} ax25_pool_t;

void ax25_pool_init(ax25_pool_t *p, ax25_pool_slot_t *slots, uint8_t n, const ax25_pool_ops_t *ops, void *ctx,
		    const char *call, uint8_t ssid);
// A frame heard (no FCS). True when it was for one of our links or for our address
bool ax25_pool_rx(ax25_pool_t *p, const uint8_t *frame, size_t n, uint32_t now_ms);
void ax25_pool_tick(ax25_pool_t *p, uint32_t now_ms);
// A new link to call-ssid; its index, or -1
int ax25_pool_connect(ax25_pool_t *p, const char *call, uint8_t ssid, const ax25l_addr_t *digis, uint8_t ndigis,
		      uint32_t now_ms);
// The slot index of the link (up or coming up) to this station, or -1
int ax25_pool_find(const ax25_pool_t *p, const ax25l_addr_t *peer);
// Link i, for its parameters (k, paclen, pid, timers) and state; NULL when out of range
ax25_link_t *ax25_pool_link(ax25_pool_t *p, uint8_t i);
// Slots with no link (disconnected)
uint8_t ax25_pool_free(const ax25_pool_t *p);

#ifdef __cplusplus
}
#endif

#endif
