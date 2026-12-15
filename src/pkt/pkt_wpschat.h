// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// WhatsPac chats (docs/WHATSPAC-PLAN.md, "Design"): a pkt_wps session plus what the radio shows of it, emoji as
// emoticons (pkt_emoji.h) both ways. The chats
// (the subscribed channels, then the direct-message correspondents), their unread counts, a history ring of the latest
// messages and posts with our own ones' receipts, who's online, the channel directory. It stamps what it sends from
// the caller's clock (and refuses with none), hands WPS's time to the caller once a session, asks the caller to keep
// the baseline (at a clean close, and at most every 10 minutes while it changes), and sends keep-alives when asked.
// Portable: no RTOS, no radio; the caller supplies the link, the clock and the store through ops.
#ifndef PKT_WPSCHAT_H
#define PKT_WPSCHAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_wps.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_WCHAT_CHATS		16u	// channels and correspondents
#define PKT_WCHAT_HIST		40u	// messages and posts kept, all chats together (RAM only)
#define PKT_WCHAT_TEXT		140u	// a kept message's text, cut at a character
#define PKT_WCHAT_DIR		24u	// the channel directory (WPS's channel list)
#define PKT_WCHAT_ONLINE	16u
#define PKT_WCHAT_NAME		24u
#define PKT_WCHAT_NAMES		16u	// names WPS told us (he), for correspondents' chats made later
#define PKT_WCHAT_LEEWAY_MS	30000	// clocks differ: a message stamped up to this much before another is not "earlier"
#define PKT_WCHAT_SAVE_MS	600000u	// the baseline kept at most this often while it changes
#define PKT_WCHAT_NONE		0xFFu

enum { PKT_WCHAT_CHANNEL = 1, PKT_WCHAT_DM = 2 };
enum {
	PKT_WCHAT_OURS = 0x01,		// we sent it
	PKT_WCHAT_ACKED = 0x02,		// WPS has it (mr / cpr)
	PKT_WCHAT_BATCH = 0x04,		// from the catch-up, not live
	PKT_WCHAT_LATE = 0x08,		// live, but older than one its chat had: the history puts it in time order
};

typedef struct {
	uint8_t kind;			// PKT_WCHAT_CHANNEL / DM, 0 a free slot
	int32_t cid;			// a channel's id
	char call[PKT_WPS_CALL];	// a correspondent's callsign
	char name[PKT_WCHAT_NAME];	// a channel's name, a correspondent's name (from he), or ""
	uint16_t unread;
	int64_t last_ms;		// the newest message's time (Unix ms), for the order
} pkt_wchat_chat_t;

typedef struct {
	uint8_t chat;			// its chat's index
	uint8_t flags;			// PKT_WCHAT_*
	int64_t ts_ms;			// the sender's stamp (Unix ms; messages are whole seconds)
	char from[PKT_WPS_CALL];
	char text[PKT_WCHAT_TEXT];
} pkt_wchat_msg_t;

typedef struct {
	int32_t cid;
	char name[PKT_WCHAT_NAME];
} pkt_wchat_dir_t;

typedef struct {
	bool (*connect)(const char *target, void *ctx);
	void (*disconnect)(void *ctx);
	bool (*send)(const uint8_t *data, size_t n, void *ctx);
	uint64_t (*now_ms)(void *ctx);					// Unix ms, 0 = no time
	void (*set_time)(int64_t unix_s, uint32_t at_ms, void *ctx);	// WPS's time (once a session)
	void (*save)(const pkt_wps_base_t *base, void *ctx);		// keep the baseline
	void (*notify)(const pkt_wchat_chat_t *c, const pkt_wchat_msg_t *m, void *ctx);	// a live one from someone
} pkt_wchat_ops_t;

typedef struct {
	pkt_wps_t wps;
	const pkt_wchat_ops_t *ops;
	void *ctx;
	pkt_wchat_chat_t chat[PKT_WCHAT_CHATS];
	pkt_wchat_msg_t hist[PKT_WCHAT_HIST];
	uint8_t hhead, hcount;		// the ring: the oldest at hhead
	pkt_wchat_dir_t dir[PKT_WCHAT_DIR];
	uint8_t ndir;
	char online[PKT_WCHAT_ONLINE][PKT_WPS_CALL];
	uint8_t nonline;
	struct {
		char call[PKT_WPS_CALL];
		char name[PKT_WCHAT_NAME];
	} names[PKT_WCHAT_NAMES];	// a ring: the oldest goes
	uint8_t nnames, names_at;
	uint32_t keepalive_ms;		// send a keep-alive after this long with nothing sent (0 never)
	uint32_t last_tx;
	bool base_dirty;
	uint32_t base_saved;
	uint32_t changes;		// counts every change (a screen redraws)
	uint32_t wps_seen;		// the session's own change count, last seen
} pkt_wchat_t;

void pkt_wchat_init(pkt_wchat_t *w, const pkt_wchat_ops_t *ops, void *ctx);
// A session (pkt_wps_open). The chats start from base's channels; the history stays from earlier sessions. With no
// channel directory (it is RAM only: none after a power-on) the login asks for the whole list (lcts 0), as WPS
// sends the list only when the login's lcts is older than its own
bool pkt_wchat_open(pkt_wchat_t *w, const char *target, const char *app, const char *mycall, const char *name,
		    const pkt_wps_base_t *base, uint32_t now_ms);
void pkt_wchat_close(pkt_wchat_t *w, uint32_t now_ms);	// leave; the baseline is kept
void pkt_wchat_rx(pkt_wchat_t *w, const uint8_t *data, size_t n, uint32_t now_ms);
void pkt_wchat_poll(pkt_wchat_t *w, bool connected, uint32_t now_ms);
static inline bool pkt_wchat_ready(const pkt_wchat_t *w) { return pkt_wps_ready(&w->wps); }
static inline bool pkt_wchat_open_now(const pkt_wchat_t *w)
{
	return w->wps.state != PKT_WPS_IDLE && w->wps.state != PKT_WPS_FAILED;
}

// The chats in the order shown: subscribed channels in subscription order, then correspondents, newest first. Fills
// order with chat indexes; returns how many
uint8_t pkt_wchat_order(const pkt_wchat_t *w, uint8_t order[PKT_WCHAT_CHATS]);
// A correspondent's chat, made if new (PKT_WCHAT_NONE when full)
uint8_t pkt_wchat_dm(pkt_wchat_t *w, const char *call);
uint8_t pkt_wchat_find_channel(const pkt_wchat_t *w, int32_t cid);
// Send text to a chat, stamped with the caller's clock. False: no session, no time, or the link took nothing
bool pkt_wchat_send(pkt_wchat_t *w, uint8_t chat, const char *text, uint32_t now_ms);
// Subscribe (fetching the last posts) or unsubscribe
bool pkt_wchat_subscribe(pkt_wchat_t *w, int32_t cid, bool on, int32_t fetch, uint32_t now_ms);
void pkt_wchat_read(pkt_wchat_t *w, uint8_t chat);	// its unread count to 0
uint16_t pkt_wchat_unread(const pkt_wchat_t *w);	// all chats
// A chat's history, oldest first: up to max entries (its newest max), into out; returns how many
uint8_t pkt_wchat_history(const pkt_wchat_t *w, uint8_t chat, const pkt_wchat_msg_t **out, uint8_t max);

#ifdef __cplusplus
}
#endif

#endif
