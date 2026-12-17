// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// INP3 on the wire: the L3RTT round-trip frame and the routing information frame (RIF) of RIPs. Our own code, from
// A. Gal DB7KG's "A New Routing Specification for Packet Radio Datagram Networks" (the Internode Protocol paper), and
// not from any implementation (docs/BORROWED.md). Total readers (any bytes, no read past the end), writers that need
// the room they say.
//
//   L3RTT frame: a layer 3 datagram from us to the node "L3RTT-0": origin (7), destination (7), time to live (1),
//                0 0 0 0, opcode 2, then text: flags and space padding. A neighbour reflects it at once, unchanged;
//                half the time it took to come back is the neighbour transport time. Flags in the text a neighbour
//                itself sends: "$N" it speaks INP, "$I4" it accepts IPv4 frames.
//   RIF:         0xFF, then RIPs. A RIP: callsign (7, shifted), hop count (1), transport time (2, MSB first, 10 ms
//                units; 60000 = 600 s = the horizon: not reachable), optional fields, 0x00 (end of packet).
//   Optional field: overall length (1: at least 2, counting these two bytes), type (1), data. Type 0 is the alias
//                (ASCII, no trailing spaces), type 1 an IP address and mask (5 bytes). Types we don't know are skipped.
//                A length byte of 0 can't start a field, so it is the end of the RIP.
#ifndef NETROM_INP3_H
#define NETROM_INP3_H

#include "netrom_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NR_INP3_HORIZON		60000u	// 600 s in 10 ms units: unreachable
#define NR_INP3_SIG		0xFFu
#define NR_L3RTT_OP		NR_OP_CONACK	// the same number as a connect acknowledge: told apart by the destination
#define NR_L3RTT_TTL		16u
#define NR_L3RTT_MAX		(NR_L3_LEN + NR_L4_LEN + 64u)
#define NR_RIF_MAX		250u	// a RIF is one I frame: at most this long

// The datagram a node sends to measure a neighbour: text of `width` bytes ("$N", then spaces); width at least 2 and
// at most 64. Returns the length
size_t nr_l3rtt_build(uint8_t *out, const ax25l_addr_t *me, size_t width);
// Whether a layer 3 datagram is an L3RTT frame: its destination is L3RTT (whatever the opcode and the SSID bits; LinBPQ
// sends opcode 5 and sets bits in the destination's SSID byte, found on the bench)
bool nr_l3rtt_is(const uint8_t *pkt, size_t n, nr_l3_t *h);
// The flags in an L3RTT text
typedef struct {
	bool inp;	// $N
	bool ipv4;	// $I4
} nr_l3rtt_flags_t;
nr_l3rtt_flags_t nr_l3rtt_flags(const uint8_t *pkt, size_t n);

typedef struct {
	ax25l_addr_t dest;
	uint8_t hops;
	uint16_t tt;		// 10 ms units; NR_INP3_HORIZON and over: not reachable
	nr_alias_t alias;	// "" when there is none
} nr_rip_t;

// Calls fn for each RIP; false (and no calls) when it isn't a well-formed RIF. A RIP whose callsign isn't valid
// is an error: the whole frame is refused, as the next RIP can't be found
bool nr_rif_parse(const uint8_t *p, size_t n, void (*fn)(const nr_rip_t *r, void *ctx), void *ctx);
// One RIP after `at` bytes of out (cap bytes in all): the new length, or 0 when it doesn't fit
size_t nr_rip_put(uint8_t *out, size_t at, size_t cap, const nr_rip_t *r);

#ifdef __cplusplus
}
#endif

#endif
