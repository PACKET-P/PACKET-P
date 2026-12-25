// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A BPQ-style mail client (pkt_mail.h)
#include "pkt_mail.h"
#include "pkt_hop.h"

#include <string.h>

#define CONNECT_MS	90000u	// the link layer gives up sooner (its retries): this is a backstop
#define LOGIN_MS	45000u	// connected, no BBS prompt by then: give up
#define HOP_MS		90000u	// "C bbs" sent at a node: its answer within this long (the hops beyond may be slow)
#define HOP_LOGIN_MS	90000u	// LOGIN_MS and QUIET_MS through a node: each line takes every hop's time
#define HOP_QUIET_MS	15000u
#define QUIET_MS	4000u	// connected to a node, nothing more said for this long: "BBS"
#define REPLY_MS	90000u	// an operation's reply (a long list at 1200 baud)
#define CLOSE_MS	5000u	// after "B", the link closed by us if the BBS hasn't

// --- small string helpers (no stdio: snprintf costs the radio 28 KB of flash) ---

static void scopy(char *d, size_t cap, const char *s, size_t n)
{
	if (n >= cap)
		n = cap - 1u;
	memcpy(d, s, n);
	d[n] = 0;
}

static void sappend(char *d, size_t cap, const char *s)
{
	size_t l = strlen(d), n = strlen(s);
	if (l + n >= cap)
		n = cap - 1u - l;
	memcpy(d + l, s, n);
	d[l + n] = 0;
}

static void sappend_u(char *d, size_t cap, unsigned v)
{
	char b[8];
	int i = (int)sizeof b - 1;
	b[i] = 0;
	do {
		b[--i] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v != 0 && i > 0);
	sappend(d, cap, b + i);
}

static bool starts(const char *s, const char *p)
{
	return strncmp(s, p, strlen(p)) == 0;
}

static bool ends(const char *s, const char *p)
{
	size_t n = strlen(s), k = strlen(p);
	return n >= k && strcmp(s + n - k, p) == 0;
}

static void changed(pkt_mail_t *m)
{
	m->changes++;
}

static void status(pkt_mail_t *m, const char *a, const char *b)
{
	scopy(m->status, sizeof m->status, a, strlen(a));
	if (b != NULL)
		sappend(m->status, sizeof m->status, b);
	changed(m);
}

static void send(pkt_mail_t *m, const char *line)
{
	(void)m->ops->send(line, m->ctx);
}

// --- parsing ---

// The next space-separated token of *s (moved past it), into out; false at the end
static bool token(const char **s, char *out, size_t cap)
{
	const char *p = *s;
	while (*p == ' ')
		p++;
	if (*p == 0)
		return false;
	const char *e = p;
	while (*e && *e != ' ')
		e++;
	scopy(out, cap, p, (size_t)(e - p));
	*s = e;
	return true;
}

static bool number(const char *t, uint16_t *v)
{
	if (*t == 0)
		return false;
	uint32_t n = 0;
	for (; *t; t++) {
		if (*t < '0' || *t > '9' || n > 6553u)
			return false;
		n = n * 10u + (uint32_t)(*t - '0');
	}
	*v = (uint16_t)n;
	return true;
}

// "%-6d %s %c%c   %5d %-7s@%-6s %-6s %-s" (BPQ's ListMessage; the @BBS left out or blank when there is none)
bool pkt_mail_parse_entry(const char *line, pkt_mail_entry_t *e)
{
	char t[24];
	const char *s = line;
	memset(e, 0, sizeof(*e));
	if (!token(&s, t, sizeof t) || !number(t, &e->num))
		return false;
	if (!token(&s, e->date, sizeof e->date) || strlen(e->date) < 5 || e->date[2] != '-')
		return false;
	if (!token(&s, e->type, sizeof e->type) || strlen(e->type) != 2)
		return false;
	if (!token(&s, t, sizeof t) || !number(t, &e->size))
		return false;
	if (!token(&s, t, sizeof t))
		return false;
	char *at = strchr(t, '@');
	if (at != NULL)
		*at = 0;	// "CALL@BBS": the call
	scopy(e->to, sizeof e->to, t, strlen(t));
	if (!token(&s, t, sizeof t))
		return false;
	if (t[0] == '@' && !token(&s, t, sizeof t))
		return false;	// "@BBS" on its own
	scopy(e->from, sizeof e->from, t, strlen(t));
	while (*s == ' ')
		s++;
	scopy(e->subject, sizeof e->subject, s, strlen(s));
	return true;
}

// The BBS prompt: BPQ's "de CALL>" (and an FBB-like "... BBS>")
static bool is_prompt(const char *l)
{
	return ends(l, ">") && (starts(l, "de ") || ends(l, "BBS>")) && strlen(l) < 40u;
}

// --- the session ---

void pkt_mail_init(pkt_mail_t *m, const pkt_mail_ops_t *ops, void *ctx)
{
	memset(m, 0, sizeof(*m));
	m->ops = ops;
	m->ctx = ctx;
}

static void fail(pkt_mail_t *m, const char *why)
{
	m->state = PKT_MAIL_FAILED;
	m->op = PKT_MAIL_OP_NONE;
	m->queued = PKT_MAIL_OP_NONE;
	status(m, why, NULL);
}

bool pkt_mail_open(pkt_mail_t *m, const char *bbs, const char *via, const char *name, uint32_t now_ms)
{
	if (pkt_mail_open_now(m) || bbs == NULL || bbs[0] == 0)
		return false;
	bool hop = via != NULL && via[0] != 0 && strcmp(via, bbs) != 0;
	if (!m->ops->connect(hop ? via : bbs, m->ctx)) {
		fail(m, "Can't connect: needs a PACKET channel");
		return false;
	}
	scopy(m->name, sizeof m->name, name, strlen(name));
	m->state = PKT_MAIL_CONNECTING;
	m->op = PKT_MAIL_OP_NONE;
	m->queued = PKT_MAIL_OP_LIST;
	m->node_bbs_sent = m->name_sent = m->hop_sent = false;
	m->via = hop;
	scopy(m->bbs, sizeof m->bbs, bbs, strlen(bbs));
	scopy(m->node, sizeof m->node, hop ? via : "", hop ? strcspn(via, " ") : 0);	// without its path
	m->len = 0;
	m->listed = false;
	m->nlist = 0;
	m->read_done = false;
	m->deadline = now_ms + CONNECT_MS;
	status(m, "Connecting to ", hop ? m->node : bbs);
	return true;
}

void pkt_mail_close(pkt_mail_t *m, uint32_t now_ms)
{
	if (!pkt_mail_open_now(m) || m->state == PKT_MAIL_CLOSING)
		return;
	if (m->state == PKT_MAIL_CONNECTING) {
		m->ops->disconnect(m->ctx);
	} else if (m->state == PKT_MAIL_NODE) {
		m->ops->disconnect(m->ctx);	// not at the BBS yet
	} else {
		send(m, "B");
	}
	m->state = PKT_MAIL_CLOSING;
	m->op = PKT_MAIL_OP_NONE;
	m->deadline = now_ms + CLOSE_MS;
	status(m, "Closing", NULL);
}

// The operation in m->op starts at the prompt
static void start(pkt_mail_t *m, uint32_t now_ms)
{
	char cmd[24] = "";
	m->step = 0;
	m->deadline = now_ms + REPLY_MS;
	m->state = PKT_MAIL_BUSY;
	switch (m->op) {
	case PKT_MAIL_OP_LIST:
		m->nlist = 0;
		m->listed = false;
		send(m, "LM");
		status(m, "Listing", NULL);
		return;
	case PKT_MAIL_OP_READ:
		m->msg_len = 0;
		m->msg[0] = 0;
		m->read_done = false;
		sappend(cmd, sizeof cmd, "R ");
		sappend_u(cmd, sizeof cmd, m->msg_num);
		send(m, cmd);
		status(m, "Reading", NULL);
		return;
	case PKT_MAIL_OP_KILL:
		m->status[0] = 0;
		sappend(cmd, sizeof cmd, "K ");
		sappend_u(cmd, sizeof cmd, m->k_num);
		send(m, cmd);
		changed(m);
		return;
	case PKT_MAIL_OP_SEND:
		sappend(cmd, sizeof cmd, "SP ");
		sappend(cmd, sizeof cmd, m->s_to);
		send(m, cmd);
		status(m, "Sending", NULL);
		return;
	default:
		m->state = PKT_MAIL_READY;
		return;
	}
}

static bool begin(pkt_mail_t *m, uint8_t op, uint32_t now_ms)
{
	if (m->state != PKT_MAIL_READY)
		return false;
	m->op = op;
	start(m, now_ms);
	return true;
}

bool pkt_mail_list(pkt_mail_t *m, uint32_t now_ms)
{
	return begin(m, PKT_MAIL_OP_LIST, now_ms);
}

bool pkt_mail_read(pkt_mail_t *m, uint16_t num, uint32_t now_ms)
{
	if (m->state != PKT_MAIL_READY)
		return false;
	m->msg_num = num;
	return begin(m, PKT_MAIL_OP_READ, now_ms);
}

bool pkt_mail_kill(pkt_mail_t *m, uint16_t num, uint32_t now_ms)
{
	if (m->state != PKT_MAIL_READY)
		return false;
	m->k_num = num;
	return begin(m, PKT_MAIL_OP_KILL, now_ms);
}

bool pkt_mail_send(pkt_mail_t *m, const char *to, const char *subject, const char *body, uint32_t now_ms)
{
	if (m->state != PKT_MAIL_READY || to[0] == 0 || strlen(to) >= sizeof m->s_to || strchr(to, ' ') != NULL)
		return false;
	scopy(m->s_to, sizeof m->s_to, to, strlen(to));
	scopy(m->s_subject, sizeof m->s_subject, subject, strlen(subject));
	scopy(m->s_body, sizeof m->s_body, body, strlen(body));
	return begin(m, PKT_MAIL_OP_SEND, now_ms);
}

static void msg_add(pkt_mail_t *m, const char *l)
{
	size_t n = strlen(l);
	if (m->msg_len == 0 && n == 0)
		return;		// no blank lines at the top
	if (m->msg_len + n + 2u > sizeof m->msg)
		return;
	memcpy(m->msg + m->msg_len, l, n);
	m->msg_len = (uint16_t)(m->msg_len + n);
	m->msg[m->msg_len++] = '\n';
	m->msg[m->msg_len] = 0;
}

// The reply ended at the prompt
static void finish(pkt_mail_t *m, uint32_t now_ms)
{
	switch (m->op) {
	case PKT_MAIL_OP_LIST:
		m->listed = true;
		if (m->nlist == 0) {
			status(m, "No messages", NULL);
		} else {
			m->status[0] = 0;
			sappend_u(m->status, sizeof m->status, m->nlist);
			sappend(m->status, sizeof m->status, m->nlist == 1 ? " message" : " messages");
			changed(m);
		}
		break;
	case PKT_MAIL_OP_READ:
		while (m->msg_len > 0 && m->msg[m->msg_len - 1u] == '\n' &&
		       (m->msg_len < 2u || m->msg[m->msg_len - 2u] == '\n'))
			m->msg[--m->msg_len] = 0;	// no blank lines at the end
		m->read_done = true;
		status(m, "", NULL);
		break;
	case PKT_MAIL_OP_KILL: {
		if (strstr(m->status, "illed") != NULL) {	// "Message #12 Killed"
			uint8_t k = 0;
			for (uint8_t i = 0; i < m->nlist; i++)
				if (m->list[i].num != m->k_num)
					m->list[k++] = m->list[i];
			m->nlist = k;
		}
		changed(m);
		break;
	}
	case PKT_MAIL_OP_SEND:
		if (m->step < 2)
			changed(m);	// the BBS said no before the text: status has its words
		break;
	default:
		break;
	}
	m->op = PKT_MAIL_OP_NONE;
	m->state = PKT_MAIL_READY;
	if (m->queued != PKT_MAIL_OP_NONE) {
		m->op = m->queued;
		m->queued = PKT_MAIL_OP_NONE;
		start(m, now_ms);
	}
}

// A link event line ("*** DISCONNECTED from X": the link layer's words, aprs_ax25.c l2_event)
static bool link_event(pkt_mail_t *m, const char *l)
{
	if (!starts(l, "*** "))
		return false;
	const char *w = l + 4;
	if (starts(w, "CONNECTED to ")) {
		return true;
	}
	if (starts(w, "DISCONNECTED from ") || starts(w, "FAILURE with ") || starts(w, "BUSY from ") ||
	    starts(w, "RESET by ")) {
		if (m->state == PKT_MAIL_CLOSING) {
			m->state = PKT_MAIL_IDLE;
			status(m, "Closed", NULL);
		} else if (pkt_mail_open_now(m)) {
			bool node = m->state == PKT_MAIL_NODE;
			fail(m, starts(w, "DISCONNECTED") ? (node ? "The node disconnected" : "The BBS disconnected") : starts(w, "BUSY") ? (m->via ? "The node is busy" : "The BBS is busy") :
				starts(w, "RESET") ? "The link was reset" : "No answer");
		}
		return true;
	}
	return false;
}

// Text came while waiting for a prompt: how long a silence from now means the other end waits for us
static void heard(pkt_mail_t *m, uint32_t now_ms)
{
	m->quiet = now_ms + (m->via && m->state == PKT_MAIL_LOGIN ? HOP_QUIET_MS : QUIET_MS);
}

static void logging_in(pkt_mail_t *m, uint32_t now_ms)
{
	m->state = PKT_MAIL_LOGIN;
	heard(m, now_ms);
	m->deadline = now_ms + (m->via ? HOP_LOGIN_MS : LOGIN_MS);
	status(m, "Logging in", NULL);
}

// The link is up: to the BBS, or to the node on the way
static void link_up(pkt_mail_t *m, uint32_t now_ms)
{
	if (!m->via) {
		logging_in(m, now_ms);
		return;
	}
	m->state = PKT_MAIL_NODE;
	heard(m, now_ms);
	m->deadline = now_ms + LOGIN_MS;
	status(m, "Connected to ", m->node);
}

static void hop(pkt_mail_t *m, uint32_t now_ms)
{
	char cmd[2 + PKT_MAIL_CALL] = "C ";
	sappend(cmd, sizeof cmd, m->bbs);
	send(m, cmd);
	m->hop_sent = true;
	m->deadline = now_ms + HOP_MS;
	status(m, "Connecting to ", m->bbs);
}

// At the node on the way: its prompt, then its answer to "C bbs". True: the line is used
static bool hop_line(pkt_mail_t *m, const char *l, uint32_t now_ms)
{
	if (!m->hop_sent) {
		if (!ends(l, "}"))
			return false;
		hop(m, now_ms);
		return true;
	}
	if (starts(l, "*** DISCONNECTED from "))
		return false;		// the link layer's: the node is gone
	const char *words;
	switch (pkt_hop_reply(l, &words)) {
	case PKT_HOP_CONNECTED:
		logging_in(m, now_ms);
		return true;
	case PKT_HOP_NO_ROUTE:
		m->ops->disconnect(m->ctx);
		fail(m, "The node has no route to the BBS");
		return true;
	case PKT_HOP_FAILED:
		m->ops->disconnect(m->ctx);
		fail(m, words);
		return true;
	default:
		return false;
	}
}

static void line_in(pkt_mail_t *m, const char *l, uint32_t now_ms)
{
	if (m->state == PKT_MAIL_CONNECTING && (starts(l, "*** CONNECTED to ") || !starts(l, "*** ")))
		link_up(m, now_ms);	// its text can come before the poll that sees it
	if (m->state == PKT_MAIL_NODE && hop_line(m, l, now_ms))
		return;
	if (link_event(m, l))
		return;
	if (m->state == PKT_MAIL_LOGIN) {
		if (strstr(l, "enter your Name") != NULL || strstr(l, "enter your name") != NULL) {
			if (!m->name_sent)
				send(m, m->name);
			m->name_sent = true;
		} else if (l[0] == '[' && ends(l, "$]")) {
			m->node_bbs_sent = true;	// a BBS's greeting ("[BPQ-6.0.26.1-IHJM$]"): no node to send "BBS"
		} else if (ends(l, "}") && !m->node_bbs_sent) {
			send(m, "BBS");		// a node's prompt: on to its BBS
			m->node_bbs_sent = true;
		} else if (is_prompt(l)) {
			m->state = PKT_MAIL_READY;
			status(m, "Connected", NULL);
			if (m->queued != PKT_MAIL_OP_NONE) {
				m->op = m->queued;
				m->queued = PKT_MAIL_OP_NONE;
				start(m, now_ms);
			}
		}
		return;
	}
	if (m->state != PKT_MAIL_BUSY)
		return;
	if (strstr(l, "<CR> = Continue") != NULL) {
		send(m, "");		// a long list's paging: on
		return;
	}
	if (is_prompt(l)) {
		finish(m, now_ms);
		return;
	}
	switch (m->op) {
	case PKT_MAIL_OP_LIST: {
		pkt_mail_entry_t e;
		if (m->nlist < PKT_MAIL_LIST && pkt_mail_parse_entry(l, &e))
			m->list[m->nlist++] = e;
		break;
	}
	case PKT_MAIL_OP_READ:
		if (!starts(l, "[End of Message"))
			msg_add(m, l);
		break;
	case PKT_MAIL_OP_KILL:
		if (l[0] != 0 && m->status[0] == 0)
			scopy(m->status, sizeof m->status, l, strlen(l));
		break;
	case PKT_MAIL_OP_SEND:
		if (m->step == 0 && strstr(l, "Enter Title") != NULL) {
			send(m, m->s_subject[0] ? m->s_subject : "(no subject)");
			m->step = 1;
		} else if (m->step == 1 && strstr(l, "Enter Message Text") != NULL) {
			// the text a line at a time ("\n" between), then /EX
			const char *b = m->s_body;
			while (*b) {
				const char *e = strchr(b, '\n');
				size_t n = e != NULL ? (size_t)(e - b) : strlen(b);
				char one[PKT_MAIL_BODY];
				scopy(one, sizeof one, b, n);
				send(m, one);
				b += n;
				if (*b == '\n')
					b++;
			}
			send(m, "/EX");
			m->step = 2;
		} else if (m->step == 2 && starts(l, "Message: ")) {
			// "Message: 12 Bid:  12_GB7PKT Size: 6"
			uint16_t num = 0;
			char t[12];
			const char *s = l + 9;
			if (token(&s, t, sizeof t) && number(t, &num)) {
				m->status[0] = 0;
				sappend(m->status, sizeof m->status, "Sent: message ");
				sappend_u(m->status, sizeof m->status, num);
				changed(m);
			}
		} else if (l[0] != 0 && m->step < 2) {
			scopy(m->status, sizeof m->status, l, strlen(l));	// what the BBS said instead
		}
		break;
	default:
		break;
	}
}

void pkt_mail_rx(pkt_mail_t *m, const uint8_t *data, size_t n, uint32_t now_ms)
{
	if (!pkt_mail_open_now(m))
		return;
	for (size_t i = 0; i < n; i++) {
		uint8_t c = data[i];
		if (c == '\n')
			continue;
		if (c == '\r') {
			m->line[m->len] = 0;
			m->len = 0;
			line_in(m, m->line, now_ms);
			if (!pkt_mail_open_now(m))
				return;
			continue;
		}
		if (m->len + 1u < sizeof m->line)
			m->line[m->len++] = (char)c;
	}
	if (m->state == PKT_MAIL_LOGIN || m->state == PKT_MAIL_NODE)
		heard(m, now_ms);	// it said something: not waiting at a node yet
}

void pkt_mail_poll(pkt_mail_t *m, bool connected, uint32_t now_ms)
{
	int32_t late = (int32_t)(now_ms - m->deadline);
	switch (m->state) {
	case PKT_MAIL_CONNECTING:
		if (connected) {
			link_up(m, now_ms);
		} else if (late >= 0) {
			m->ops->disconnect(m->ctx);
			fail(m, "No answer");
		}
		break;
	case PKT_MAIL_NODE:
		if (!connected) {
			fail(m, "The link went down");
		} else if (!m->hop_sent && ((int32_t)(now_ms - m->quiet) >= 0 || late >= 0)) {
			hop(m, now_ms);		// it said its CTEXT and waits
		} else if (late >= 0) {
			m->ops->disconnect(m->ctx);
			fail(m, "No answer from the BBS's node");
		}
		break;
	case PKT_MAIL_LOGIN:
	case PKT_MAIL_READY:
	case PKT_MAIL_BUSY:
		if (!connected) {
			fail(m, "The link went down");
			break;
		}
		if (m->state == PKT_MAIL_LOGIN && !m->node_bbs_sent && !m->name_sent &&
		    (int32_t)(now_ms - m->quiet) >= 0) {
			// Quiet with no BBS prompt: a node that said its CTEXT and waits. On to its BBS
			send(m, "BBS");
			m->node_bbs_sent = true;
		}
		if (late < 0)
			break;
		if (m->state == PKT_MAIL_LOGIN) {
			m->ops->disconnect(m->ctx);
			fail(m, "No BBS prompt");
		} else if (m->state == PKT_MAIL_BUSY) {
			send(m, "B");
			m->ops->disconnect(m->ctx);
			fail(m, "No reply from the BBS");
		}
		break;
	case PKT_MAIL_CLOSING:
		if (!connected) {
			m->state = PKT_MAIL_IDLE;
			status(m, "Closed", NULL);
		} else if (late >= 0) {
			m->ops->disconnect(m->ctx);
			m->deadline = now_ms + CLOSE_MS;
		}
		break;
	default:
		break;
	}
}
