// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A tiny NET/ROM node: it hears and sends NODES broadcasts, keeps interlinks to its neighbours, forwards other nodes'
// datagrams, takes and opens layer 4 circuits, and gives the users who connect to it four commands:
//   N [name]            the nodes it knows (or one node's routes)
//   P                   its ports
//   C <name>            connect through the network to a node by alias or callsign (NET/ROM)
//   C <port> <call>     connect directly out of a port (AX.25), no NET/ROM
//   B                   bye
// Anything else answers "? N P C B". Portable and sans-io (the caller feeds it frames and the time, and takes frames
// out through ops->tx). Our own code (docs/BORROWED.md); docs/NETROM-PLAN.md has the design.
//
// A user's connection to the node is told from a neighbour's interlink by who it is: a connection from a station in the
// routing table is an interlink and gets no banner; any other is a user. A connection that sends PID 0xCF data is an
// interlink whatever it was taken for.
#ifndef PKT_NODE_H
#define PKT_NODE_H

#include "ax25_pool.h"
#include "netrom_circ.h"
#include "netrom_route.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef NODE_LINKS
#define NODE_LINKS	4u	// AX.25 links at once: users and interlinks
#endif
#define NODE_SESSIONS	(NODE_LINKS + NR_CIRCUITS)
#define NODE_PENDING	6u	// datagrams waiting for an interlink to come up
#define NODE_PORTS	1u	// radio ports (port 0 is user's port 1)

typedef struct {
	// One frame to send (no FCS) out of a port
	void (*tx)(uint8_t port, const uint8_t *frame, size_t n, void *ctx);
} pkt_node_ops_t;

typedef enum { SK_NONE, SK_LINK, SK_CIRC } node_sk_t;
typedef enum { SM_CMD, SM_CONNECTING, SM_BRIDGE } node_sm_t;
typedef enum { LR_NONE, LR_USER, LR_INTERLINK, LR_OUT } node_role_t;	// LR_OUT: a link we opened for a user

typedef struct {
	node_sk_t kind;
	uint8_t idx;
	node_sm_t mode;
	node_sk_t tkind;		// bridged to (or connecting to)
	uint8_t tidx;
	bool closing;			// B: disconnect when what's queued is out
	bool leg;			// the far end of a connection a user asked for (not a user itself)
	bool greet;			// the banner and prompt are still to send (the transport isn't ready to carry them yet)
	uint8_t len;
	char line[48];
	uint16_t pend_n;		// bytes for the transport that it couldn't take yet
	uint8_t pend[512];
	char target[10];		// for the messages
} node_sess_t;

typedef struct {
	ax25l_addr_t nbr;
	uint32_t at;			// when it was queued
	uint16_t n;
	uint8_t d[NR_L3_LEN + NR_L4_LEN + NR_INFO_MAX];
} node_pending_t;

typedef enum { INP_UNKNOWN, INP_NO, INP_YES } node_inp_state_t;

// What the node keeps per neighbour for INP3 (the table has what the routes need)
typedef struct {
	node_inp_state_t state;		// does it speak INP3
	bool outstanding;		// a probe of ours is out
	bool probe_dialled;		// we opened its interlink only to find out: closed again if it doesn't
	uint32_t probe_at, sent_at, dial_at, rif_at;	// 0 = none
} node_inp_t;

typedef struct {
	const pkt_node_ops_t *ops;
	void *ctx;
	// Settings (defaults from pkt_node_init)
	uint8_t port_quality[NODE_PORTS];	// of the link on each port: 192
	uint32_t nodes_first_ms;		// the first NODES broadcast after start: 5000
	uint32_t nodes_interval_ms;		// then every: 1800000
	const char *banner;			// sent to a user who connects (NULL: none)
	bool inp3;				// speak INP3 to neighbours that do (off: it is plain NET/ROM)
	uint32_t l3rtt_interval_ms;		// between probes of a neighbour: 300000
	uint8_t l3rtt_width;			// the probe's text, 16 bytes
	// State
	ax25_pool_t pool;
	ax25_pool_slot_t slot[NODE_LINKS];
	node_role_t role[NODE_LINKS];
	nr_table_t rt;
	nr_circs_t circs;
	node_sess_t sess[NODE_SESSIONS];
	node_inp_t inp[NR_MAX_NBRS];
	node_pending_t pend[NODE_PENDING];	// a ring: oldest first
	uint8_t pend_head, pend_n;
	uint32_t now;
	uint32_t nodes_at;
	// Counters
#ifdef PKT_NODE_DEBUG
	uint8_t dbg_nr[64], dbg_rif[96];	// the last datagram dropped for want of a route, the last RIF that didn't parse
	uint8_t dbg_nr_n, dbg_rif_n;
#endif
	uint32_t fwd, dropped, ttl_expired, no_route, nodes_heard, nodes_sent, probes_sent, probes_back, rifs_in, rifs_out;
} pkt_node_t;

void pkt_node_init(pkt_node_t *n, const pkt_node_ops_t *ops, void *ctx, const char *call, uint8_t ssid,
		   const char *alias, uint32_t now_ms);
// A frame heard (no FCS) on a port: true when the node took it (NODES, or for one of its links)
bool pkt_node_rx(pkt_node_t *n, uint8_t port, const uint8_t *frame, size_t len, uint32_t now_ms);
// Every few tens of milliseconds
void pkt_node_tick(pkt_node_t *n, uint32_t now_ms);
// Send our NODES broadcast now (the timer does it too)
void pkt_node_send_nodes(pkt_node_t *n, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif
