// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// AX.25 2.0 connected mode (the link layer, modulo 8): one link between our address and a peer's, optionally through
// up to two digipeaters. Written from the AX.25 2.0 specification (TAPR, 1998: 4.3 frames, 6 procedures). Portable:
// no RTOS, no clock of its own (the caller passes milliseconds), frames out through a callback, so the host tests run
// it as the radio does.
//
//   ax25_link_init(&l, &ops, ctx, "G0ABC", 0)       our address
//   ax25_link_connect(&l, "GB7PKT", 0, digis, n, now)  SABM; AX25_EV_CONNECTED or AX25_EV_FAILED later
//   ax25_link_send(&l, data, n, now)                  queued, segmented into I frames of paclen
//   ax25_link_rx(&l, frame, n, now)                   every frame heard (it takes those for this link)
//   ax25_link_tick(&l, now)                           every few tens of ms: T1, T2, T3
//   ax25_link_disconnect(&l, now)                     DISC; AX25_EV_DISCONNECTED (held while our SABM is unanswered)
//   ax25_link_abort(&l, now)                          the same, but a connect still unanswered just stops: no frame
//
// Incoming connections: a SABM to our address is taken when accept is set (ax25_link_t.accept), answered DM otherwise.
#ifndef AX25_LINK_H
#define AX25_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// These three can be set before this header is included, to shrink a link (a NET/ROM interlink carries whole
// datagrams of up to 256 bytes, in a window of 2 or 4, and has no use for the stream ring)
#ifndef AX25_LINK_PACLEN_MAX
#define AX25_LINK_PACLEN_MAX	256u	// the largest information field we send (we take up to AX25_LINK_RX_MAX)
#endif
#ifndef AX25_LINK_SLOTS
#define AX25_LINK_SLOTS		8u	// sent-and-unacknowledged frames kept: 1, 2, 4 or 8; the window is at most this
#endif
#ifndef AX25_LINK_SEND_RING
#define AX25_LINK_SEND_RING	1024u	// bytes waiting to be framed
#endif
#define AX25_LINK_RX_MAX	256u
#define AX25_LINK_DIGIS		2u
#define AX25_LINK_PID_NONE	0xF0u	// no layer 3
#define AX25_LINK_PID_NETROM	0xCFu	// NET/ROM (and INP3)
#define AX25_LINK_FRAME_MAX	(7u * (2u + AX25_LINK_DIGIS) + 2u + AX25_LINK_RX_MAX)

typedef struct {
	char call[7];		// up to 6 characters, NUL terminated, upper case
	uint8_t ssid;		// 0-15
} ax25l_addr_t;

typedef enum {
	AX25_DISCONNECTED,
	AX25_AWAITING_CONNECTION,	// our SABM out
	AX25_CONNECTED,
	AX25_TIMER_RECOVERY,		// T1 ran out: polling the peer
	AX25_AWAITING_RELEASE,		// our DISC out
} ax25_state_t;

typedef enum {
	AX25_EV_CONNECTED,	// ours answered, or the peer's SABM taken (incoming)
	AX25_EV_DISCONNECTED,	// either end's DISC, or a DM
	AX25_EV_FAILED,		// no answer after the retries (connect or link failure)
	AX25_EV_BUSY,		// the peer answered our SABM with DM
	AX25_EV_RESET,		// the peer reset the link (a SABM while connected): AX.25 2.2's DL-ERROR (F); followed by
				// AX25_EV_CONNECTED when frames were lost (sent and unacknowledged, or queued)
} ax25_event_t;

typedef struct {
	// One frame to send (no FCS), in full: addresses, control, PID, information
	void (*send)(const uint8_t *frame, size_t n, void *ctx);
	// In-order data from the peer (an I frame's information field)
	void (*deliver)(const uint8_t *data, size_t n, void *ctx);
	void (*event)(ax25_event_t ev, void *ctx);
} ax25_link_ops_t;

typedef struct {
	const ax25_link_ops_t *ops;
	void *ctx;
	ax25l_addr_t me, peer;
	ax25l_addr_t digis[AX25_LINK_DIGIS];	// the path to the peer, in order
	uint8_t ndigis;
	bool accept;		// take incoming connections
	// Parameters (set after init; the defaults are AX.25's usual ones)
	uint8_t k;		// window 1-7
	uint8_t n2;		// retries
	uint16_t paclen;	// 1-AX25_LINK_PACLEN_MAX
	uint8_t pid;		// the PID of the I frames we send (AX25_LINK_PID_NONE until set)
	uint8_t rx_pid;		// the PID of the last I frame taken: valid while deliver is running
	uint32_t t1_ms;		// FRACK: the wait for an acknowledgement, scaled by the path (1 + 2 x digis)
	uint32_t t2_ms;		// the delay before an acknowledgement nothing else carries
	uint32_t t3_ms;		// the idle time before we poll the peer
	// State
	ax25_state_t state;
	uint8_t vs, vr, va;	// V(S), V(R), V(A)
	uint8_t rc;		// retries so far
	bool peer_busy;		// RNR heard
	bool reject_sent;	// a REJ out, waiting for the frame it asked for
	bool ack_pending;	// an I frame in to acknowledge
	bool disc_held;		// a disconnect asked for while our SABM is unanswered: acted on when it is (UA or DM)
	uint32_t t1_at, t2_at, t3_at;	// deadlines; 0 = stopped
	// Sent and not acknowledged, by N(S)
	uint16_t slot_len[AX25_LINK_SLOTS];
	uint8_t slot[AX25_LINK_SLOTS][AX25_LINK_PACLEN_MAX];	// by N(S) & (AX25_LINK_SLOTS - 1)
	// Waiting to be framed
	uint8_t ring[AX25_LINK_SEND_RING];
	uint16_t r_head, r_len;
	// Counters
	uint32_t i_out, i_in, retries, rejects;
} ax25_link_t;

void ax25_link_init(ax25_link_t *l, const ax25_link_ops_t *ops, void *ctx, const char *call, uint8_t ssid);
bool ax25_link_connect(ax25_link_t *l, const char *call, uint8_t ssid, const ax25l_addr_t *digis, uint8_t ndigis,
		       uint32_t now_ms);
// Disconnect. While our SABM is still unanswered the request is held (AX.25 2.2 figc4.2's save): a UA brings the
// link up and DISC follows, a DM or the retries running out end it
void ax25_link_disconnect(ax25_link_t *l, uint32_t now_ms);
// Disconnect, but a connect still unanswered stops at once without a frame (a user's cancel)
void ax25_link_abort(ax25_link_t *l, uint32_t now_ms);
// Bytes queued (all or none): false when they don't fit or the link isn't up
bool ax25_link_send(ax25_link_t *l, const uint8_t *data, size_t n, uint32_t now_ms);
size_t ax25_link_room(const ax25_link_t *l);
// One datagram as one I frame, boundaries kept (layer 3 over PID 0xCF: NET/ROM packets must not be merged or split):
// true when it went out (or is in the window for resending). False when the link isn't up, the peer sent RNR, the
// stream ring has bytes waiting, the window is full, or n is 0 or above paclen: the caller keeps it and tries again
bool ax25_link_send_msg(ax25_link_t *l, const uint8_t *data, size_t n, uint32_t now_ms);
// Whether ax25_link_send_msg would take a datagram now
bool ax25_link_msg_room(const ax25_link_t *l);
// A DM from us to the sender of an incoming SABM (or other command), for a station with no link to spare: frame is
// the frame heard, me our address. True when it was a command to us and the DM was sent
bool ax25_link_refuse(const ax25_link_ops_t *ops, void *ctx, const ax25l_addr_t *me, const uint8_t *frame, size_t n);
// A frame heard (no FCS). True when it was this link's (or an incoming SABM it took or refused)
bool ax25_link_rx(ax25_link_t *l, const uint8_t *frame, size_t n, uint32_t now_ms);
void ax25_link_tick(ax25_link_t *l, uint32_t now_ms);
static inline bool ax25_link_up(const ax25_link_t *l)
{
	return l->state == AX25_CONNECTED || l->state == AX25_TIMER_RECOVERY;
}
// Nothing left to send or to be acknowledged
bool ax25_link_idle(const ax25_link_t *l);

// "G0ABC-3" or "G0ABC" into a; false if it isn't a callsign
bool ax25l_addr_parse(const char *s, ax25l_addr_t *a);
void ax25l_addr_text(const ax25l_addr_t *a, char out[10]);
// The frame's destination is a (call and SSID) and every digipeater in its path has repeated it
bool ax25l_frame_for(const uint8_t *frame, size_t n, const ax25l_addr_t *a);

#ifdef __cplusplus
}
#endif

#endif
