// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A WhatsPac client: WPS's protocol (github.com/k-ahn2/wps, docs/protocol) over the radio's connected-mode link
// (docs/WHATSPAC-PLAN.md). Connect to a node, start its WPS application ("WPS" at its prompt; none when WPS has its own
// callsign), send the connect object with what we already hold, take the catch-up WPS sends, then live messages,
// posts and presence. Portable: no RTOS, no radio, no clock (the caller stamps what it sends). The link behind ops;
// what came in fed to pkt_wps_rx; pkt_wps_poll for the time outs and the link's state.
//
// Framing (docs/WHATSPAC-PLAN.md, "The protocol"): one JSON object a line. WPS ends its lines with CR, we with CR LF.
// WPS compresses a frame when that is shorter: C3 80, base64(zlib(json)), C3 80. Ours are plain, ASCII-only JSON. With
// compress set, the shorter of that and whatspyc's form, C3 83 C2 80, base64(zlib(json)), C3 83 C2 80 (the bytes WPS's
// inbound check matches) goes instead: off by default, because WPS decodes each socket read as UTF-8 by itself and
// drops the link when an AX.25 frame boundary falls inside one of those two-byte characters (tests/wps_split.py), about
// 3 % of the time a boundary at PACLEN 128.
#ifndef PKT_WPS_H
#define PKT_WPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_deflate.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_WPS_LINE		2048u	// one line received (a compressed one as base64). The largest seen: 972 B (chl)
#define PKT_WPS_JSON		4096u	// one frame's JSON after inflating. The largest seen: 1682 B (chl, 15 channels)
#define PKT_WPS_TX		768u	// one frame we send, as JSON
#define PKT_WPS_TEXT		256u	// a message's or post's text in an event (UTF-8, cut at a character)
#define PKT_WPS_CALL		10u
#define PKT_WPS_NAME		32u
#define PKT_WPS_ID		32u
#define PKT_WPS_CHANNELS	8u	// channels in the connect baseline
#define PKT_WPS_VERSION		"0.1.0"

// What we hold, sent in the connect object so WPS sends only what's newer (and kept up to date as frames come in, for
// the caller to store): messages in Unix seconds, posts and the channel list in milliseconds
typedef struct {
	int32_t cid;
	int64_t lp, le, led;		// the last post, post emoji and post edit we hold
} pkt_wps_chan_t;

typedef struct {
	int64_t lm, le, led;		// the last message, message emoji and message edit
	int64_t lhts;			// the newest name / last seen (he) we hold
	int64_t lcts;			// the channel list's timestamp (0 none: WPS sends it)
	pkt_wps_chan_t ch[PKT_WPS_CHANNELS];
	uint8_t nch;
} pkt_wps_base_t;

typedef enum {
	PKT_WPS_IDLE,			// no session
	PKT_WPS_CONNECTING,		// the link is being set up
	PKT_WPS_NODE,			// connected to the node: waiting for its text to stop, then the application command
	PKT_WPS_APP,			// the command sent (or WPS's own callsign connected): waiting before the connect object
	PKT_WPS_HANDSHAKE,		// the connect object sent: waiting for WPS's
	PKT_WPS_SYNC,			// WPS's catch-up coming in, until it goes quiet
	PKT_WPS_LIVE,			// caught up: live traffic
	PKT_WPS_CLOSING,		// the link being closed
	PKT_WPS_FAILED,			// no session: status says why
} pkt_wps_state_t;

typedef enum {
	PKT_WPS_EV_STATE,		// state changed (text: the status)
	PKT_WPS_EV_CONNECTED,		// WPS's connect reply: n1 new messages, n2 new posts, flag a new user
	PKT_WPS_EV_SYNCED,		// the catch-up is over
	PKT_WPS_EV_MESSAGE,		// a direct message: from, to, text, ts (s), id, reply; flag: from a batch
	PKT_WPS_EV_POST,		// a channel post: cid, from, text, ts (ms); ts2 and to: the post replied to; flag: batch
	PKT_WPS_EV_MSG_ACK,		// WPS has our message: id
	PKT_WPS_EV_POST_ACK,		// WPS has our post: ts (ours, ms), ts2 (WPS's, ms)
	PKT_WPS_EV_ONLINE,		// who's online, a fresh list: from is each call in turn (n1 its index, n2 the count)
	PKT_WPS_EV_USER_ON,		// from came online (flag: at a replication peer)
	PKT_WPS_EV_USER_OFF,		// from went offline
	PKT_WPS_EV_CHANNEL,		// a channel of the list: cid, n1 its group, name, text (its description)
	PKT_WPS_EV_CHANNELS_DONE,	// the list is over: ts its timestamp (ms)
	PKT_WPS_EV_PAUSED,		// a channel with too many new posts to send: cid, n1 posts waiting
	PKT_WPS_EV_HAM,			// a user's name and last seen: from, name, ts (last seen, s)
	PKT_WPS_EV_USER,		// an enquiry's answer: from, flag registered, name, ts (last seen, s)
	PKT_WPS_EV_SUBSCRIBED,		// cid, flag subscribed, n1 posts waiting
	PKT_WPS_EV_TIME,		// WPS's time: ts (Unix s) was the time at at_ms (our connect object sent: WPS stamps
					// it as it takes it, so late by the link's one-way delay; whole seconds)
	PKT_WPS_EV_ERROR,		// WPS's error (z): n1 its level, text
} pkt_wps_ev_type_t;

typedef struct {
	uint8_t type;			// pkt_wps_ev_type_t
	bool flag;
	int32_t cid, n1, n2;
	int64_t ts, ts2;
	uint32_t at_ms;			// when it came in
	char from[PKT_WPS_CALL], to[PKT_WPS_CALL];
	char id[PKT_WPS_ID], reply[PKT_WPS_ID];
	char name[PKT_WPS_NAME];
	char text[PKT_WPS_TEXT];
} pkt_wps_ev_t;

typedef struct {
	bool (*connect)(const char *target, void *ctx);	// "CALL [DIGI ...]"
	void (*disconnect)(void *ctx);
	bool (*send)(const uint8_t *data, size_t n, void *ctx);	// raw bytes on the link; false: no room now
	void (*event)(const pkt_wps_ev_t *ev, void *ctx);
} pkt_wps_ops_t;

typedef struct {
	uint32_t frames, compressed, bad, oversize, sent, sent_compressed;
	uint16_t json_max, line_max;	// the largest seen
} pkt_wps_stats_t;

typedef struct {
	const pkt_wps_ops_t *ops;
	void *ctx;
	uint8_t state;			// pkt_wps_state_t
	bool learn_time;		// ask WPS about our own callsign after connecting (EV_TIME)
	bool compress;			// send the compressed form when shorter (see the framing note above)
	bool ue_sent, discard;
	char mycall[PKT_WPS_CALL];	// without the SSID: WPS's user
	char name[PKT_WPS_NAME];
	char app[32];			// the node's command for WPS ("WPS"), "" for none; several, one at each node's
					// prompt, split by ';' ("C SIPBPQ;WPS": each but the last connects onward)
	uint8_t app_at;			// app's next command
	bool hop_wait;			// a command that connects onward sent: waiting for "Connected"
	pkt_wps_base_t base;
	uint32_t deadline, last_rx;
	uint32_t c_ms;			// when our connect object went
	char status[48];
	uint32_t changes;		// counts every change (a screen redraws)
	pkt_wps_stats_t st;
	pkt_wps_ev_t ev;		// the event being handed out
	uint16_t len;			// line[] in use
	// The receive buffers: a line as it comes, and a compressed one's JSON. Inside the struct (PKT_WPS_LINE,
	// PKT_WPS_JSON) unless built with CONFIG_PKT_WPS_SCRATCH, where the caller lends them (pkt_wps_buffers: the RT3S's
	// idle flash-stub buffer, docs/RT3S-PORT-PLAN.md). NULL: none, no session opens
	uint8_t *line;
	char *json;
	uint16_t line_cap, json_cap;
#if !(defined(CONFIG_PKT_WPS_SCRATCH) && CONFIG_PKT_WPS_SCRATCH)
	uint8_t line_store[PKT_WPS_LINE];
	char json_store[PKT_WPS_JSON];
#endif
	char tx[PKT_WPS_TX];
	uint8_t zbuf[PKT_WPS_TX];
	uint8_t frame[PKT_WPS_TX * 4 / 3 + 16];
	uint16_t work[PKT_DEFLATE_WORK];
} pkt_wps_t;

void pkt_wps_init(pkt_wps_t *w, const pkt_wps_ops_t *ops, void *ctx);
// Lend the receive buffers (CONFIG_PKT_WPS_SCRATCH): line_cap bytes for a line, json_cap for a compressed line's JSON.
// NULL takes them back: an open session ends at once (the link dropped, state FAILED) and nothing touches them after
void pkt_wps_buffers(pkt_wps_t *w, uint8_t *line, uint16_t line_cap, char *json, uint16_t json_cap);
// Connect to target ("CALL [DIGI ...]"), run app at its prompt ("" none; "C NODE;WPS" a command at each node's), log in as mycall (an SSID is dropped) with
// name, sending base. False: a session is open, or the link refused
bool pkt_wps_open(pkt_wps_t *w, const char *target, const char *app, const char *mycall, const char *name,
		  const pkt_wps_base_t *base, uint32_t now_ms);
void pkt_wps_close(pkt_wps_t *w, uint32_t now_ms);
// The link's text, as it comes
void pkt_wps_rx(pkt_wps_t *w, const uint8_t *data, size_t n, uint32_t now_ms);
// The time outs; and the link's state (connected true once it is up, false after: the session ends)
void pkt_wps_poll(pkt_wps_t *w, bool connected, uint32_t now_ms);
static inline bool pkt_wps_ready(const pkt_wps_t *w)
{
	return w->state == PKT_WPS_SYNC || w->state == PKT_WPS_LIVE;
}

// Sending, once connected (false: not connected, too long, or the link has no room): ts is the caller's clock
bool pkt_wps_message(pkt_wps_t *w, const char *to, const char *text, int64_t ts_s, const char *reply_id);
bool pkt_wps_post(pkt_wps_t *w, int32_t cid, const char *text, int64_t ts_ms, int64_t reply_ts, const char *reply_from);
bool pkt_wps_subscribe(pkt_wps_t *w, int32_t cid, bool on, int64_t last_post);
bool pkt_wps_fetch_posts(pkt_wps_t *w, int32_t cid, int32_t count);	// cpb: the channel's last count posts
bool pkt_wps_unpause(pkt_wps_t *w, int32_t cid, int32_t count);		// cu
bool pkt_wps_channel_list(pkt_wps_t *w);				// chl, from base.lcts
bool pkt_wps_enquire(pkt_wps_t *w, const char *call);			// ue
bool pkt_wps_keepalive(pkt_wps_t *w);
bool pkt_wps_send_json(pkt_wps_t *w, const char *json, size_t n);	// any frame, framed and maybe compressed

// The framing alone (pkt_wps_send_json and the tests). Frame: json as a plain line (with compress, the shorter of that
// and the compressed line), CR LF ended, into out; its length, 0 if it doesn't fit. zbuf / zcap: room for the
// compressed form
size_t pkt_wps_frame(const char *json, size_t n, uint8_t *out, size_t cap, uint8_t *zbuf, size_t zcap, uint16_t *work,
		     bool compress);
// Unframe one line (no CR or LF): a plain one is the JSON itself (*out = line); a compressed one (any of the three
// delimiters) is base64-decoded in place and inflated into json (cap bytes, NUL-terminated). False if it doesn't decode
// or fit
bool pkt_wps_unframe(uint8_t *line, size_t n, char *json, size_t cap, const char **out, size_t *outn);

#ifdef __cplusplus
}
#endif

#endif
