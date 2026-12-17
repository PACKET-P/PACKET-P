// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// NET/ROM layer 4: circuits between nodes (connect, windowed acknowledged data, choke, disconnect). Our own code from
// the published behaviour (docs/BORROWED.md). Portable, no allocation, no clock of its own (milliseconds passed in).
//
// A circuit is a byte stream between a user at one node and something at another. Layer 3 (routing, the interlinks)
// is the caller's: packets come in through nr_circ_rx and go out through ops->send as layer 4 bytes for a node.
//
//   index/id: each end names the circuit by its own index (the slot) and id (a counter, to tell reuses apart); every
//   frame carries the receiver's pair, so a stale frame for a reused slot is dropped.
//   Data: information frames numbered mod 256 in a window of up to NR_CIRC_WINDOW, each carrying the next number
//   expected; an acknowledge frame alone when there is no data to carry it (after t2); a NAK flag asks for a resend.
//   Time: an unanswered frame is sent again after t1, up to n2 times, then the circuit is dropped.
#ifndef NETROM_CIRC_H
#define NETROM_CIRC_H

#include "netrom_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef NR_CIRCUITS
#define NR_CIRCUITS	4u
#endif
#define NR_CIRC_WINDOW	4u	// 1, 2 or 4; the most frames kept for resending

typedef enum { NRC_FREE, NRC_CONNECTING, NRC_CONNECTED, NRC_DISCONNECTING } nr_circ_state_t;
typedef enum { NRC_EV_CONNECTED, NRC_EV_REFUSED, NRC_EV_DISCONNECTED } nr_circ_event_t;

typedef struct {
	nr_circ_state_t state;
	bool outbound;
	uint8_t id;			// ours
	uint8_t peer_idx, peer_id;
	ax25l_addr_t peer_node;		// where the frames go
	ax25l_addr_t user;
	uint8_t window;			// agreed
	uint8_t vs, va, vr;		// send, acknowledged, receive: mod 256
	bool peer_choke;		// the peer can't take data now
	bool ack_due;
	uint8_t tries;
	uint32_t t1_at, t2_at;		// 0 = stopped
	uint8_t slot_len[NR_CIRC_WINDOW];
	uint8_t slot[NR_CIRC_WINDOW][NR_INFO_MAX];
} nr_circ_t;

struct nr_circs;

typedef struct {
	// Layer 4 bytes (header and payload) for the node `dest`: the caller wraps them in layer 3 and routes them
	void (*send)(const ax25l_addr_t *dest, const uint8_t *pkt, size_t n, void *ctx);
	// In-order data on circuit c: true if taken; false leaves it unacknowledged for the peer to send again
	bool (*deliver)(uint8_t c, const uint8_t *data, size_t n, void *ctx);
	// (the circuit is already free for REFUSED and DISCONNECTED)
	void (*event)(uint8_t c, nr_circ_event_t ev, void *ctx);
	// A connect request arrived for circuit c (already allocated): true to accept it
	bool (*incoming)(uint8_t c, const nr_conreq_t *req, void *ctx);
} nr_circ_ops_t;

typedef struct nr_circs {
	const nr_circ_ops_t *ops;
	void *ctx;
	ax25l_addr_t me;
	uint8_t window;		// ours to offer (1 to NR_CIRC_WINDOW; default 4)
	uint32_t t1_ms;		// default 60000
	uint32_t t2_ms;		// default 1000
	uint8_t n2;		// default 3
	uint8_t next_id;
	nr_circ_t c[NR_CIRCUITS];
} nr_circs_t;

void nr_circ_init(nr_circs_t *cs, const nr_circ_ops_t *ops, void *ctx, const ax25l_addr_t *me);
// Open a circuit to a node for a user: its index, or -1 when none is free
int nr_circ_connect(nr_circs_t *cs, const ax25l_addr_t *node, const ax25l_addr_t *user, uint32_t now_ms);
// A layer 4 packet that came from `origin`'s layer 3 header
void nr_circ_rx(nr_circs_t *cs, const ax25l_addr_t *origin, const uint8_t *pkt, size_t n, uint32_t now_ms);
// Data out: the bytes taken (all of them, or as many as the window holds now)
size_t nr_circ_send(nr_circs_t *cs, uint8_t c, const uint8_t *data, size_t n, uint32_t now_ms);
// Bytes nr_circ_send would take now
size_t nr_circ_room(const nr_circs_t *cs, uint8_t c);
void nr_circ_disconnect(nr_circs_t *cs, uint8_t c, uint32_t now_ms);
void nr_circ_tick(nr_circs_t *cs, uint32_t now_ms);
size_t nr_circ_active(const nr_circs_t *cs);

#ifdef __cplusplus
}
#endif

#endif
