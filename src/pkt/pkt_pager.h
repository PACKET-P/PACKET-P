// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The pager: POCSAG pages received on a frequency of their own, whatever channel is selected (pkt_pocsag.h decodes them).
// Hold keeps the receiver there; Scan goes back and forth between the selected FM channel and it, as APRS mode's two do
// (docs/spec/aprs.md 9.2, 9.3), and only one of the two modes is on. The radio core tunes (radio_sm.c) and hands over
// the discriminator's samples; this keeps the settings and the pages. Receive only.
#ifndef PKT_PAGER_H
#define PKT_PAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_pocsag.h"
#include "pkt_rubric.h"

#define PKT_PAGER_RICS		4u
#define PKT_PAGER_FREQ_DEFAULT	439987500u	// DAPNET's
#define PKT_PAGER_POOL		1536u		// the pages kept, newest last: 7 of the longest, or some 30 short ones
#define PKT_PAGER_KNOWN		40u		// rubrics listed: those followed and the others heard
#define PKT_PAGER_REPEAT_MS	300000u		// the same page again within this is the network's repeat: dropped

enum { PKT_PAGER_OFF, PKT_PAGER_HOLD, PKT_PAGER_SCAN, PKT_PAGER_MODES };	// as aprs_mode_t

typedef struct {
	uint32_t hz;
	uint32_t ric[PKT_PAGER_RICS];	// 0: none
	uint16_t baud;			// 512, 1200, 2400
	uint8_t mode;			// PKT_PAGER_*
	bool rubrics;			// take DAPNET's rubrics (pkt_rubric.h); off, their pages are like any other
	uint8_t follow[(PKT_RUBRIC_MAX + 8u) / 8u];	// bit n: rubric n's news is kept
	bool german;			// [ \ ] { | } ~ are shown as the German letters a German network sends as them
	bool all;			// keep every page, not only those to our RICs (they alert only when ours, or no RIC is set)
} pkt_pager_cfg_t;

typedef struct {
	uint32_t ric, ms;		// when it came (hal_millis)
	uint8_t func, kind, lost;	// pkt_pocsag_page_t's
	bool ours, unread;
	uint8_t rubric;			// 0: a page; else news of this rubric, func its item number
	char text[PKT_POCSAG_TEXT_MAX + 1u];
} pkt_pager_page_t;

typedef struct {
	uint8_t count, unread;
	uint32_t serial;		// counts the pages kept (the UI's banner)
	uint8_t news, news_unread;	// the rubrics' news kept, apart from the pages
	uint32_t news_serial;		// changes when a rubric's news, name or place in the list does
	uint32_t heard, repeats, others;	// decoded in all; dropped as repeats; to other RICs
	pkt_pocsag_stats_t rx;
	bool running;			// the receiver runs on the pager's frequency now
} pkt_pager_view_t;

typedef struct {
	uint8_t num, count, unread;	// its number, the news kept
	bool followed;
	char name[PKT_RUBRIC_NAME_LEN + 1u];	// "" until heard; saved while followed (pkt_pager_poll)
} pkt_pager_rubric_t;

void pkt_pager_cfg_default(pkt_pager_cfg_t *c);
bool pkt_pager_cfg_ok(const pkt_pager_cfg_t *c);

// The UI and the debug link, any task
void pkt_pager_get_cfg(pkt_pager_cfg_t *c);
bool pkt_pager_set_cfg(const pkt_pager_cfg_t *c);	// saved; false: out of range
void pkt_pager_yield(void);				// APRS mode was turned on: the pager's is off
void pkt_pager_view(pkt_pager_view_t *v);
bool pkt_pager_get(uint8_t i, pkt_pager_page_t *out, bool read);	// 0 the newest; read: no longer unread
bool pkt_pager_delete(uint8_t i);
void pkt_pager_clear(void);				// the news too
bool pkt_pager_rubric(uint8_t i, pkt_pager_rubric_t *out);	// those known: followed first, then the others, by number
bool pkt_pager_rubric_find(uint8_t num, pkt_pager_rubric_t *out);
bool pkt_pager_follow(uint8_t num, bool on);		// saved; off drops its news. False: no such number, or the list is full
bool pkt_pager_news(uint8_t num, uint8_t i, pkt_pager_page_t *out, bool read);	// 0 the newest

// The housekeeping task: saves the followed rubrics' names (codeplug_kv.h CODEPLUG_KEY_PAGER_RUBRIC), reads them at start
void pkt_pager_poll(uint32_t now_ms);

// The radio core
void pkt_pager_init(void);				// after the settings are loaded, and when they change underneath
uint8_t pkt_pager_mode(uint32_t *hz);			// PKT_PAGER_*
uint32_t pkt_pager_dwell_ms(void);			// Scan: long enough here to notice a preamble
void pkt_pager_rx_start(void);
void pkt_pager_rx(const int16_t *s, size_t n, uint32_t now_ms);
void pkt_pager_rx_stop(uint32_t now_ms);
bool pkt_pager_rx_busy(void);				// a transmission is being received: stay
bool pkt_pager_rx_stale(void);				// the speed changed: start again
bool pkt_pager_wide(void);				// the board's wide data receive for the tap, not its narrow one
#if CONFIG_POCSAG_TX
void pkt_pager_wide_set(bool wide);			// test builds: to compare the two
#endif

#endif
