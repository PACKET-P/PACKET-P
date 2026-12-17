// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// NET/ROM on the wire: addresses, the NODES broadcast, the layer 3 and layer 4 headers and the connect request.
// Our own code, from the published packet formats (docs/BORROWED.md, docs/NETROM-PLAN.md). Portable and total: every
// reader takes any bytes and says false rather than reading past the end; writers need the room they document.
//
// Formats (all addresses are AX.25 shifted, 7 bytes: six characters <<1, then 0x60 | SSID << 1):
//   NODES info field (UI to "NODES", PID 0xCF):  0xFF, the sender's alias (6, space padded, plain ASCII),
//                    then entries of 21: destination (7), its alias (6), best neighbour (7), quality (1); 11 at most
//   Layer 3:         origin (7), destination (7), time to live (1)                              = 15
//   Layer 4:         b0, b1, b2, b3, opcode and flags (1)                                       = 5, then the payload
//                    opcode in the low nibble, flags above: choke 0x80, NAK 0x40, more follows 0x20
//   Connect request: window (1), user (7), node (7), [timeout in seconds, 2 bytes little endian]
//   Connect ack:     [accepted window (1)]; refused = the choke flag on the acknowledge
#ifndef NETROM_WIRE_H
#define NETROM_WIRE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ax25_link.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NR_PID			0xCFu
#define NR_ALIAS_LEN		6u
#define NR_NODES_SIG		0xFFu
#define NR_NODES_HDR		7u	// signature and the sender's alias
#define NR_NODES_ENTRY		21u
#define NR_NODES_PER_FRAME	11u
#define NR_NODES_MAX		(NR_NODES_HDR + NR_NODES_PER_FRAME * NR_NODES_ENTRY)
#define NR_L3_LEN		15u
#define NR_L4_LEN		5u
#define NR_INFO_MAX		236u	// user bytes in one layer 4 information frame (a datagram is 256 at most)
#define NR_TTL_DEFAULT		25u

typedef struct {
	char s[NR_ALIAS_LEN + 1u];	// NUL terminated, no trailing spaces; may be empty
} nr_alias_t;

// An address from / to 7 shifted bytes. The reader refuses anything that isn't letters and digits then spaces
bool nr_addr_read(const uint8_t *p, ax25l_addr_t *a);
void nr_addr_write(uint8_t *p, const ax25l_addr_t *a);
bool nr_addr_eq(const ax25l_addr_t *a, const ax25l_addr_t *b);

// An alias from / to 6 plain bytes (printable ASCII, then spaces or NULs)
bool nr_alias_read(const uint8_t *p, nr_alias_t *a);
void nr_alias_write(uint8_t *p, const char *alias);

// ---- NODES ----
typedef struct {
	ax25l_addr_t dest;
	nr_alias_t alias;
	ax25l_addr_t nbr;	// the sender's best neighbour for dest
	uint8_t quality;	// 0-255
} nr_node_entry_t;

// Calls fn for each entry of a NODES info field; false (and no calls) when it isn't one: wrong signature, an alias
// that isn't text, or a length that isn't 7 + 21 x entries. An entry whose addresses are not valid is skipped
bool nr_nodes_parse(const uint8_t *info, size_t n, nr_alias_t *sender,
		    void (*fn)(const nr_node_entry_t *e, void *ctx), void *ctx);
// 7 bytes, then nr_nodes_put_entry's 21 each
void nr_nodes_put_header(uint8_t *out, const char *alias);
void nr_nodes_put_entry(uint8_t *out, const nr_node_entry_t *e);

// ---- layer 3 ----
typedef struct {
	ax25l_addr_t origin, dest;
	uint8_t ttl;
} nr_l3_t;
bool nr_l3_read(const uint8_t *p, size_t n, nr_l3_t *h);
void nr_l3_write(uint8_t *out, const nr_l3_t *h);

// ---- layer 4 ----
enum { NR_OP_EXT = 0, NR_OP_CONREQ = 1, NR_OP_CONACK = 2, NR_OP_DISCREQ = 3, NR_OP_DISCACK = 4, NR_OP_INFO = 5,
       NR_OP_INFACK = 6 };
#define NR_F_CHOKE	0x80u
#define NR_F_NAK	0x40u
#define NR_F_MORE	0x20u

// b[0], b[1]: the circuit index and id of the receiver (of the sender in a connect request); b[2], b[3]: our own
// index and id in a connect request and acknowledge, else the send and receive sequence numbers
typedef struct {
	uint8_t b[4];
	uint8_t op;		// NR_OP_*
	uint8_t flags;		// NR_F_*
} nr_l4_t;
bool nr_l4_read(const uint8_t *p, size_t n, nr_l4_t *h);	// opcodes above NR_OP_INFACK are refused
void nr_l4_write(uint8_t *out, const nr_l4_t *h);

typedef struct {
	uint8_t window;
	ax25l_addr_t user, node;	// who is calling, and from which node
	bool has_timeout;
	uint16_t timeout_s;
} nr_conreq_t;
bool nr_conreq_read(const uint8_t *p, size_t n, nr_conreq_t *c);
size_t nr_conreq_write(uint8_t *out, const nr_conreq_t *c);	// 15 or 17 bytes

#ifdef __cplusplus
}
#endif

#endif
