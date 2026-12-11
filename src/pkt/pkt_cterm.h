// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A chat client on a serial terminal (docs/WHATSPAC-PLAN.md, "The serial chat client"): the radio's chats (WhatsPac's
// channels and correspondents, APRS Chat's group) read and written from a terminal program, a line at a time.
// Portable: no RTOS, no radio; the chats behind ops (the radio's glue puts WhatsPac and APRS Chat there), text out
// through ops->write.
//
// Two looks, switched with /ansi (the choice is the caller's to keep):
//   plain   ASCII only (a character past it shows as '?'), "[#packet-general] 14:05 G4XYZ: text"; for old terminals,
//           printers, anything that shows escape codes as junk.
//   ANSI    UTF-8, each callsign bold in its station color (the radio's own, the nearest of the 256-color set), the time
//           dim, other chats' names bold, a colored prompt; a message that comes in while a line is half typed is
//           printed above it and the line put back. A status bar on the bottom row (every chat numbered as /open N
//           takes it, the open one in brackets, "+n" new; the source's state at the right) when the terminal says
//           its size: asked with the cursor position report (ESC[999;999H ESC[6n) at open, Ctrl-L or /redraw, a
//           chat opened, and every 15 s while idle (a serial terminal never says it was resized). No answer: no bar,
//           the screen just scrolls.
// A message of ours shows "(sending)" until the source has it (ops->message's PKT_CTERM_WAITING gone). Then in ANSI,
// when nothing was printed below it since and the terminal said its size, its line is rewritten in place with a dim
// "✓"; else (and in plain) a "sent" line follows.
// Typing: a line is sent to the open chat; a line starting with '/' is a command (/help lists them); Backspace, Ctrl-U
// (the line), Ctrl-C (/quit). With t->home, chat 0 is Home: the source's overview (who is online, the channels),
// first in the bar and the Tab order, and where the client opens when nothing is unread. ANSI: Tab and Shift-Tab (Right and Left on an empty line) open the next and the previous
// chat, keeping what was typed. Other keys' escape sequences are ignored.
#ifndef PKT_CTERM_H
#define PKT_CTERM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_CTERM_LINE		200u	// what may be typed on one line
#define PKT_CTERM_NONE		0xFFu	// no chat
#define PKT_CTERM_HOME		0xFDu	// the overview, chat 0 ("Home"), when the caller offers one (t->home)
#define PKT_CTERM_CHATS		32u	// at most this many in ops->list
#define PKT_CTERM_NAME		24u
#define PKT_CTERM_COLOR_NONE	0xFFFFFFFFu
#define PKT_CTERM_PENDING	4u	// sent messages watched for the source's acknowledgment ("✓ sent")
#define PKT_CTERM_ACK_MS	1000u

enum {
	PKT_CTERM_CHANNEL = 1,		// a WhatsPac channel: "#name"
	PKT_CTERM_DM,			// a WhatsPac correspondent: their callsign
	PKT_CTERM_GROUP,		// APRS Chat's group: its name as is
};

typedef struct {
	uint8_t kind;			// PKT_CTERM_CHANNEL ...
	char name[PKT_CTERM_NAME];	// without the '#'
	char detail[PKT_CTERM_NAME];	// a correspondent's name, ""
	uint16_t unread;
} pkt_cterm_chat_t;

enum {
	PKT_CTERM_OURS = 0x01,		// we sent it
	PKT_CTERM_LATE = 0x02,		// came after a newer one: shown in its time order
	PKT_CTERM_WAITING = 0x04,	// ours, not yet acknowledged
};

typedef struct {
	const char *from;		// the caller's storage, until its next call
	const char *text;
	int64_t ts_ms;			// Unix ms; 0 no time
	uint8_t flags;			// PKT_CTERM_*
} pkt_cterm_msg_t;

struct pkt_cterm;

// The chats by id (a byte the caller keeps stable while the chat lasts; PKT_CTERM_NONE never one)
typedef struct {
	size_t (*write)(const char *s, size_t n, void *ctx);	// what fitted
	size_t (*room)(void *ctx);				// what write takes now
	uint8_t (*list)(uint8_t *ids, uint8_t max, void *ctx);	// the chats in the order shown
	bool (*chat)(uint8_t id, pkt_cterm_chat_t *out, void *ctx);
	uint8_t (*count)(uint8_t id, void *ctx);		// its messages kept
	bool (*message)(uint8_t id, uint8_t k, pkt_cterm_msg_t *out, void *ctx);	// k: 0 the oldest, in time order
	bool (*send)(uint8_t id, const char *text, void *ctx);	// false: not sent (the caller may say why first)
	void (*read)(uint8_t id, void *ctx);			// shown: nothing unread
	// A chat by what was typed: "#packet-general", "packet-general", "G4XYZ" (made if new, where the source can),
	// "aprs"; PKT_CTERM_NONE: none
	uint8_t (*find)(const char *name, void *ctx);
	void (*when)(int64_t ms, char *out, size_t cap, void *ctx);	// "14:05", "Mon", "3 Dec"; "" no time
	uint32_t (*color)(const char *call, void *ctx);	// 0xRRGGBB, PKT_CTERM_COLOR_NONE the terminal's own
	// The source's own commands (/connect, /leave, /join ...: name without the '/', upper case; args as typed).
	// False: not one of its own. It answers with pkt_cterm_say
	bool (*command)(struct pkt_cterm *t, const char *name, const char *args, void *ctx);
	void (*help)(struct pkt_cterm *t, void *ctx);		// its commands' lines for /help
	void (*ansi)(bool on, void *ctx);			// /ansi: keep the choice
	void (*quit)(void *ctx);				// /quit, Ctrl-C: the port goes back
	void (*status)(char *out, size_t cap, void *ctx);	// the source's state for the status bar ("Online"); NULL none
	// Home's page (t->home): who is online, the channels... printed with pkt_cterm_print
	void (*overview)(struct pkt_cterm *t, void *ctx);
} pkt_cterm_ops_t;

typedef struct pkt_cterm {
	const pkt_cterm_ops_t *ops;
	void *ctx;
	const char *title;		// the greeting's name ("Frames"); NULL "PACKET/P chat". The caller's, set before open
	bool home;			// the caller offers an overview (ops->overview): chat 0, "Home", first. Set before open
	bool open;
	bool ansi;
	uint8_t cur;			// the open chat
	char line[PKT_CTERM_LINE + 1];
	char work[PKT_CTERM_LINE + 1];	// a line being acted on (kept off the stack: the radio's UI task is small)
	uint8_t len;
	uint8_t esc;			// in an escape sequence: 1 after ESC, 2 inside "ESC [", 3 after "ESC O"
	char csi[12];			// an "ESC [" sequence's parameters, for the terminal's size reports
	uint8_t csi_len;
	uint16_t rows, cols;		// the terminal's size, as it said (0: not known: no status bar)
	uint32_t now_ms, asked_ms, typed_ms;	// pkt_cterm_poll's time; the size last asked; the last byte typed
	uint32_t bar_sig;		// what the status bar shows, as a checksum: redrawn when it changes
	uint8_t want;			// cursor reports still to come for the last ask: 2 the size, then 1 where it is
	uint16_t rows_seen, cols_seen;	// the first report's
	bool cr;			// the last byte was CR (an LF after it is the same line end)
	bool prompted;			// the prompt (and the line typed) is the last thing shown
	// History being printed, a message at a time as the port takes it
	uint8_t hist_id, hist_k, hist_end;
	// Ours shown as "(sending)": looked for again (pkt_cterm_poll, each PKT_CTERM_ACK_MS) until the source has it
	struct {
		uint8_t id;
		uint8_t rows;		// ANSI: the terminal rows its line took (0: not known, no rewriting it)
		int64_t ts_ms;
		uint32_t line;		// lines when it was shown: none since, it is just above the prompt
	} pend[PKT_CTERM_PENDING];
	uint8_t npend;
	uint32_t pend_ms;
	// What was written, as the terminal shows it: lines (each '\n'), the column (characters since '\r', escape
	// sequences not counted), an escape sequence's state; the last message line's width
	uint32_t lines;
	uint16_t col, msg_w;
	uint8_t oesc;
} pkt_cterm_t;

void pkt_cterm_init(pkt_cterm_t *t, const pkt_cterm_ops_t *ops, void *ctx, bool ansi);
// The port is ours: the greeting, the chats, the first with something unread (else the first) opened
void pkt_cterm_open(pkt_cterm_t *t);
void pkt_cterm_input(pkt_cterm_t *t, const uint8_t *buf, size_t n);
// More history as the port takes it, the status bar, the size asked again (call often)
void pkt_cterm_poll(pkt_cterm_t *t, uint32_t now_ms);
// A live message in chat id (not ours: those were shown as sent)
void pkt_cterm_incoming(pkt_cterm_t *t, uint8_t id, const pkt_cterm_msg_t *m);
// A line from the source (a status, a command's answer): printed above the line being typed
void pkt_cterm_say(pkt_cterm_t *t, const char *text);
// A line of the source's own text (Home's page), plain or bold, as pkt_cterm_say otherwise
void pkt_cterm_print(pkt_cterm_t *t, const char *text, bool bold);
// The open chat's prompt and the line typed so far, again
void pkt_cterm_prompt(pkt_cterm_t *t);
// 0xRRGGBB to the nearest of xterm's 256 colors (16-231 the 6x6x6 cube, 232-255 the grays)
uint8_t pkt_cterm_xterm256(uint32_t rgb);

#ifdef __cplusplus
}
#endif

#endif
