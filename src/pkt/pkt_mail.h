// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A BPQ-style mail client over the radio's connected-mode link (DM32-packet CONNECTED-PACKET-PLAN.md phase 6): connect
// to a BBS (a node's call: "BBS" at its prompt; or through another node: "C bbs" at its prompt), log in (a new user's name asked for), list my messages (LM), read one
// (R n), send one (SP call, title, text, /EX), kill one (K n), leave (B). The commands and replies are LinBPQ's BBS
// (the same set as most BBSes: FBB, JNOS); a reply ends at the BBS prompt ("de CALL>").
// Portable: no RTOS, no radio. The link behind ops; what came in fed to pkt_mail_rx (the link's text, with the link
// layer's "*** CONNECTED to ..." lines); pkt_mail_poll for the time outs. One session, one operation at a time.
#ifndef PKT_MAIL_H
#define PKT_MAIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_MAIL_LIST		12u	// messages listed (the newest: BPQ lists newest first)
#define PKT_MAIL_MSG		1024u	// a message read: its header lines and text
#define PKT_MAIL_SUBJECT	33u
#define PKT_MAIL_BODY		200u
#define PKT_MAIL_CALL		12u	// "G0ABC-12" and the NUL, or "ALL"

typedef struct {
	uint16_t num;
	char date[8];			// "07-Dec"
	char type[3];			// type and status: "PN" (personal, not read), "PY" (read), "BN" (bulletin)
	uint16_t size;
	char to[PKT_MAIL_CALL], from[PKT_MAIL_CALL];
	char subject[PKT_MAIL_SUBJECT];
} pkt_mail_entry_t;

typedef enum {
	PKT_MAIL_IDLE,			// no session
	PKT_MAIL_CONNECTING,		// the link is being set up
	PKT_MAIL_NODE,			// connected to the node on the way: its prompt, "C bbs", its "Connected to"
	PKT_MAIL_LOGIN,			// connected: waiting for the BBS prompt (a node's: "BBS" sent; a new user: the name)
	PKT_MAIL_READY,			// at the BBS prompt
	PKT_MAIL_BUSY,			// an operation's reply coming in
	PKT_MAIL_CLOSING,		// "B" sent
	PKT_MAIL_FAILED,		// no session: status says why
} pkt_mail_state_t;

typedef enum { PKT_MAIL_OP_NONE, PKT_MAIL_OP_LIST, PKT_MAIL_OP_READ, PKT_MAIL_OP_SEND, PKT_MAIL_OP_KILL } pkt_mail_op_t;

typedef struct {
	bool (*connect)(const char *target, void *ctx);	// "CALL [DIGI ...]"
	void (*disconnect)(void *ctx);
	bool (*send)(const char *line, void *ctx);	// a line; the callee adds the CR
} pkt_mail_ops_t;

typedef struct {
	const pkt_mail_ops_t *ops;
	void *ctx;
	uint8_t state;			// pkt_mail_state_t
	uint8_t op, step;		// the operation running (pkt_mail_op_t) and where it is
	uint8_t queued;			// an operation asked for before the BBS prompt (the list, on open)
	bool node_bbs_sent;		// "BBS" sent at a node's prompt
	bool name_sent;
	bool via;			// through another node: bbs holds who to ask it for
	bool hop_sent;			// "C bbs" sent at that node
	char bbs[PKT_MAIL_CALL];
	char node[PKT_MAIL_CALL];	// that node's call, for the status
	char name[PKT_MAIL_CALL];	// a new user's name (our callsign)
	uint32_t deadline;		// the current wait gives up then (ms)
	uint32_t quiet;			// logging in: nothing said until then, "BBS" (a node waiting at its CTEXT)
	char line[160];			// the line coming in
	uint8_t len;
	// Results
	pkt_mail_entry_t list[PKT_MAIL_LIST];
	uint8_t nlist;
	bool listed;			// list[] is the BBS's answer to the last LM
	char msg[PKT_MAIL_MSG];		// the message read: "From: ...\n...", then its text
	uint16_t msg_len, msg_num;
	bool read_done;			// msg[] holds message msg_num
	char status[48];		// what the last step came to ("3 messages", "Message #12 killed", "No answer")
	uint32_t changes;		// counts every change (a screen redraws)
	// SEND's message
	char s_to[PKT_MAIL_CALL], s_subject[PKT_MAIL_SUBJECT], s_body[PKT_MAIL_BODY];
	uint16_t k_num;			// KILL's message
} pkt_mail_t;

void pkt_mail_init(pkt_mail_t *m, const pkt_mail_ops_t *ops, void *ctx);
// Connect to bbs (a node's call too: "BBS" is sent at its prompt) and list my messages; name: what a new user is asked
// for. via: "" straight to bbs, which may then have a path ("CALL [DIGI ...]"); else the node to connect to first
// ("CALL [DIGI ...]"), asked for bbs ("C bbs"). False: a session is open, or the link refused
bool pkt_mail_open(pkt_mail_t *m, const char *bbs, const char *via, const char *name, uint32_t now_ms);
// "B" and the link closed
void pkt_mail_close(pkt_mail_t *m, uint32_t now_ms);
// Operations at the prompt (false: not ready, or the arguments don't fit)
bool pkt_mail_list(pkt_mail_t *m, uint32_t now_ms);
bool pkt_mail_read(pkt_mail_t *m, uint16_t num, uint32_t now_ms);
bool pkt_mail_kill(pkt_mail_t *m, uint16_t num, uint32_t now_ms);
bool pkt_mail_send(pkt_mail_t *m, const char *to, const char *subject, const char *body, uint32_t now_ms);
// The link's text, as it comes
void pkt_mail_rx(pkt_mail_t *m, const uint8_t *data, size_t n, uint32_t now_ms);
// The time outs; and the link going down (connected false after it was up) ends the session
void pkt_mail_poll(pkt_mail_t *m, bool connected, uint32_t now_ms);
static inline bool pkt_mail_open_now(const pkt_mail_t *m)
{
	return m->state != PKT_MAIL_IDLE && m->state != PKT_MAIL_FAILED;
}

// One BPQ list line ("1      07-Dec PN       6 2E0SIP@GB7PKT 2E0SIP Hello"): false when it is not one
bool pkt_mail_parse_entry(const char *line, pkt_mail_entry_t *e);

#ifdef __cplusplus
}
#endif

#endif
