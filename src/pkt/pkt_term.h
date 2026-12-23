// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A TNC2-like terminal on a serial port (DM32-packet CONNECTED-PACKET-PLAN.md phase 5): command mode ("cmd:"), and
// converse mode while connected (what is typed goes to the link, a line at a time). Ctrl-C goes back to command mode.
// Portable: no RTOS, no radio; the radio's link and settings behind ops, text out through ops->write.
//
// Commands (upper or lower case, the first letters as shown in capitals are enough where a TNC2 takes them):
//   Connect CALL [Via DIGI [DIGI]]   Disconnect      Converse (K)      MONitor ON|OFF
//   MYcall [CALL[-n]|n|OFF] (this session)      DISPlay      KISS ON      QUIT      Help (?)
//   ECHO [ON|OFF]: what is typed sent back (on; off for an app that shows its own lines)
//   FRAMES (WPS)   ACHAT (APRSCHAT): a chat client, each its own (Frames: the WhatsPac protocol, to a WPS)
//   Read only (the PACKET channel's mode and the Packet settings, set on the radio): MODE  PACLEN  MAXframe  FRACK
//   RETRY  TXDELAY; with a value they answer "?Set in Settings > Packet"
#ifndef PKT_TERM_H
#define PKT_TERM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_TERM_LINE	128u

// The chat clients' sources: separate services (WhatsPac on the packet channel, APRS Chat on the APRS frequency),
// so never one client for both
enum { PKT_TERM_CHAT_WPS = 1, PKT_TERM_CHAT_APRS = 2 };

typedef struct {
	void (*write)(const char *s, size_t n, void *ctx);	// text to the user (CR LF line ends)
	// The link: connect ("CALL [DIGI ...]"), disconnect, send (false: no room), and its state
	bool (*connect)(const char *target, void *ctx);
	void (*disconnect)(void *ctx);
	bool (*send)(const uint8_t *data, size_t n, void *ctx);
	bool (*connected)(void *ctx);
	// Parameters: get / set by name ("MYCALL", "MODE", "PACLEN", "MAXFRAME", "FRACK", "RETRY", "TXDELAY",
	// "MONITOR"); set false = refused. get writes the value as text
	bool (*get)(const char *name, char *out, size_t max, void *ctx);
	bool (*set)(const char *name, const char *value, void *ctx);
	void (*leave)(bool kiss, void *ctx);	// QUIT (false) or KISS ON (true): the terminal closes
	// FRAMES / ACHAT: the port to the chat client (src/pkt/pkt_cterm.c) for that source (PKT_TERM_CHAT_*) until it
	// quits; false (or NULL): not in this build. The terminal stays open behind it, its prompt back with pkt_term_open
	bool (*chat)(uint8_t source, void *ctx);
	// The link is up for one of the radio's own clients (Frames, Mail): that client's name. Such a link isn't the
	// terminal's: no converse on it, and Connect, Disconnect and Converse refused. NULL (or no op): it may be
	const char *(*busy)(void *ctx);
} pkt_term_ops_t;

typedef struct {
	const pkt_term_ops_t *ops;
	void *ctx;
	bool open;		// the terminal is in use (Ctrl-C opened it)
	bool converse;		// typing goes to the link
	bool was_connected;
	bool handed;		// the last command gave the port to the chat client: no prompt after it
	bool no_echo;		// ECHO OFF: typing isn't sent back (the caller may set it; init leaves echo on)
	uint32_t idle_ms;	// the caller's: when the user last typed (for an idle close)
	char line[PKT_TERM_LINE];
	uint8_t len;
} pkt_term_t;

void pkt_term_init(pkt_term_t *t, const pkt_term_ops_t *ops, void *ctx);
// Ctrl-C from a closed terminal: open it at the prompt
void pkt_term_open(pkt_term_t *t);
// Bytes the user typed
void pkt_term_input(pkt_term_t *t, const uint8_t *buf, size_t n);
// One whole command line, as typed at the prompt but without the echo and the prompt after it (the radio's own
// Terminal: a line from its editor, the replies through ops->write). The terminal need not be open
void pkt_term_command(pkt_term_t *t, const char *line);
// The parameter a word names ("PAC" -> "PACLEN", any case), else NULL
const char *pkt_term_param(const char *w);
// Data from the link (shown as it comes, CR as CR LF); and a poll for state changes (connected: converse mode;
// disconnected: back to the prompt)
void pkt_term_link_data(pkt_term_t *t, const uint8_t *data, size_t n);
void pkt_term_poll(pkt_term_t *t);
static inline bool pkt_term_mid_line(const pkt_term_t *t)
{
	return t->open && t->len > 0;
}

#ifdef __cplusplus
}
#endif

#endif
