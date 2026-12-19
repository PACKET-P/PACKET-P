// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A TNC2-like terminal (pkt_term.h)
#include "pkt_term.h"

#include <ctype.h>
#include <string.h>

#define CTRL_C	0x03
#define BS	0x08
#define DEL	0x7F

static void put(pkt_term_t *t, const char *s)
{
	t->ops->write(s, strlen(s), t->ctx);
}

static void prompt(pkt_term_t *t)
{
	put(t, "cmd:");
}

// The radio's own client holding the link (ops->busy), else NULL
static const char *busy(const pkt_term_t *t)
{
	return t->ops->busy != NULL ? t->ops->busy(t->ctx) : NULL;
}

// The link is up and the terminal's to use (not a client's on the radio)
static bool mine(const pkt_term_t *t)
{
	return t->ops->connected(t->ctx) && busy(t) == NULL;
}

// "?Link in use by Frames"
static bool refuse_busy(pkt_term_t *t)
{
	const char *who = busy(t);
	if (who == NULL)
		return false;
	put(t, "?Link in use by ");
	put(t, who);
	put(t, "\r\n");
	return true;
}

void pkt_term_init(pkt_term_t *t, const pkt_term_ops_t *ops, void *ctx)
{
	memset(t, 0, sizeof(*t));
	t->ops = ops;
	t->ctx = ctx;
}

void pkt_term_open(pkt_term_t *t)
{
	if (!t->open) {
		t->open = true;
		put(t, "\r\nPACKET/P TNC (HELP for commands)\r\n");
	}
	t->converse = false;
	t->len = 0;
	put(t, "\r\n");
	prompt(t);
}

// Does word w abbreviate command c (at least min letters)?
static bool is(const char *w, const char *c, size_t min)
{
	size_t n = strlen(w);
	if (n < min || n > strlen(c))
		return false;
	for (size_t i = 0; i < n; i++)
		if (toupper((unsigned char)w[i]) != c[i])
			return false;
	return true;
}

static void show(pkt_term_t *t, const char *name)
{
	char v[40];
	if (t->ops->get(name, v, sizeof v, t->ctx)) {
		put(t, name);
		put(t, " ");
		put(t, v);
		put(t, "\r\n");
	}
}

static const char *param_of(const char *w);

// The parameters and how short each may be typed
static const struct {
	const char *name;
	size_t min;
} params[] = { { "MONITOR", 3 }, { "MYCALL", 2 }, { "MODE", 4 }, { "PACLEN", 6 }, { "MAXFRAME", 3 }, { "FRACK", 5 },
	       { "RETRY", 5 }, { "TXDELAY", 2 } };

const char *pkt_term_param(const char *w)
{
	char u[12];
	size_t n = 0;
	for (; w[n] && n < sizeof u - 1u; n++)
		u[n] = (char)toupper((unsigned char)w[n]);
	u[n] = '\0';
	return param_of(u);
}

static const char *param_of(const char *w)
{
	for (size_t i = 0; i < sizeof params / sizeof params[0]; i++)
		if (is(w, params[i].name, params[i].min))
			return params[i].name;
	return NULL;
}

// One command line
static void command(pkt_term_t *t, char *s)
{
	const char *param;
	char *args = s;
	while (*args && !isspace((unsigned char)*args))
		args++;
	if (*args)
		*args++ = '\0';
	while (isspace((unsigned char)*args))
		args++;
	for (char *p = args; *p; p++)
		*p = (char)toupper((unsigned char)*p);
	if (!*s) {
		return;
	} else if (is(s, "CONNECT", 1)) {
		// "CALL [V|VIA DIGI [DIGI]]" -> "CALL DIGI DIGI"
		char target[48];
		size_t k = 0;
		char *tok = args;
		bool first = true;
		while (*tok) {
			char *end = tok;
			while (*end && !isspace((unsigned char)*end) && *end != ',')
				end++;
			size_t wl = (size_t)(end - tok);
			bool via = (wl == 1 && tok[0] == 'V') || (wl == 3 && strncmp(tok, "VIA", 3) == 0);
			if (wl && !via && k + wl + 2 < sizeof target) {
				if (!first)
					target[k++] = ' ';
				memcpy(target + k, tok, wl);
				k += wl;
				first = false;
			}
			tok = end;
			while (*tok && (isspace((unsigned char)*tok) || *tok == ','))
				tok++;
		}
		target[k] = '\0';
		if (k == 0)
			put(t, "?Connect to whom\r\n");
		else if (busy(t) != NULL)
			(void)refuse_busy(t);
		else if (t->ops->connected(t->ctx))
			put(t, "?Already connected\r\n");
		else if (!t->ops->connect(target, t->ctx))
			put(t, "?Can't connect (not a PACKET channel, or a bad callsign)\r\n");
	} else if (is(s, "DISCONNECT", 1)) {
		if (!refuse_busy(t))
			t->ops->disconnect(t->ctx);
	} else if (is(s, "CONVERSE", 4) || is(s, "K", 1) || is(s, "TRANSPARENT", 5)) {
		if (mine(t))
			t->converse = true;
		else if (!refuse_busy(t))
			put(t, "?Not connected\r\n");
	} else if ((param = param_of(s)) != NULL) {
		// Read only but MYCALL (this session) and MONITOR (this terminal's): the link runs on the PACKET channel's
		// mode and the Packet settings, set on the radio (user, 2026-12-10)
		bool own = strcmp(param, "MYCALL") == 0 || strcmp(param, "MONITOR") == 0;
		if (*args && !own)
			put(t, "?Set in Settings > Packet\r\n");
		else if (*args && !t->ops->set(param, args, t->ctx))
			put(t, "?Bad value\r\n");
		else
			show(t, param);
	} else if (is(s, "DISPLAY", 4)) {
		show(t, "MYCALL");
		show(t, "MODE");
		put(t, "From Settings > Packet:\r\n");
		show(t, "TXDELAY");
		show(t, "PACLEN");
		show(t, "MAXFRAME");
		show(t, "FRACK");
		show(t, "RETRY");
		show(t, "MONITOR");
		if (busy(t) != NULL) {
			put(t, "Link: in use by ");
			put(t, busy(t));
			put(t, "\r\n");
		} else {
			put(t, t->ops->connected(t->ctx) ? "Link: connected\r\n" : "Link: disconnected\r\n");
		}
	} else if (is(s, "ECHO", 4)) {
		if (strcmp(args, "ON") == 0 || strcmp(args, "OFF") == 0)
			t->no_echo = args[1] == 'F';
		else if (*args)
			put(t, "?ECHO ON|OFF\r\n");
		put(t, t->no_echo ? "ECHO OFF\r\n" : "ECHO ON\r\n");
	} else if (is(s, "KISS", 4)) {
		if (strcmp(args, "ON") == 0) {
			put(t, "KISS on (Ctrl-C: back here)\r\n");
			t->open = false;
			t->ops->leave(true, t->ctx);
		} else {
			put(t, "?KISS ON\r\n");
		}
	} else if (is(s, "FRAMES", 5) || is(s, "WPS", 3) || is(s, "ACHAT", 5) || is(s, "APRSCHAT", 5)) {
		uint8_t src = s[0] == 'A' || s[0] == 'a' ? PKT_TERM_CHAT_APRS : PKT_TERM_CHAT_WPS;
		if (t->ops->chat == NULL || !t->ops->chat(src, t->ctx))
			put(t, src == PKT_TERM_CHAT_WPS ? "?No Frames in this build\r\n" : "?No APRS Chat in this build\r\n");
		else
			t->handed = true;	// the chat client has the port: no prompt here
	} else if (is(s, "QUIT", 4) || is(s, "EXIT", 4)) {
		put(t, "Bye\r\n");
		t->open = false;
		t->ops->leave(false, t->ctx);
	} else if (is(s, "HELP", 1) || strcmp(s, "?") == 0) {
		put(t, "Connect CALL [Via DIGI [DIGI]]  Disconnect  Converse (K)  MONitor ON|OFF\r\n"
		       "MYcall [CALL[-n]|n|OFF] (this session)  DISPlay  ECHO ON|OFF  KISS ON  QUIT   Ctrl-C: back here from converse\r\n"
		       "FRAMES: Frames   ACHAT: APRS Chat   (chat a line at a time; /quit back here)\r\n"
		       "Read only (set on the radio): MODE  PACLEN  MAXframe  FRACK  RETRY  TXDELAY\r\n");
	} else {
		put(t, "?EH\r\n");
	}
}

void pkt_term_command(pkt_term_t *t, const char *line)
{
	char s[PKT_TERM_LINE];
	size_t n = strlen(line);
	if (n > sizeof s - 1u)
		n = sizeof s - 1u;
	memcpy(s, line, n);
	s[n] = '\0';
	while (n > 0 && (s[n - 1u] == '\r' || s[n - 1u] == '\n'))
		s[--n] = '\0';
	char *p = s;
	while (isspace((unsigned char)*p))
		p++;
	command(t, p);
}

void pkt_term_input(pkt_term_t *t, const uint8_t *buf, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		uint8_t b = buf[i];
		if (b == CTRL_C) {
			pkt_term_open(t);
			continue;
		}
		if (!t->open)
			continue;
		if (b == '\n')
			continue;	// CR ends a line; a terminal's CR LF is one end
		if (b == BS || b == DEL) {
			if (t->len > 0) {
				t->len--;
				if (!t->no_echo)
					put(t, "\b \b");
			}
			continue;
		}
		if (b == '\r') {
			put(t, "\r\n");
			if (t->converse) {
				t->line[t->len++] = '\r';
				if (!t->ops->send((const uint8_t *)t->line, t->len, t->ctx))
					put(t, "?Busy: not sent\r\n");
				t->len = 0;
			} else {
				t->line[t->len] = '\0';
				t->len = 0;
				t->handed = false;
				command(t, t->line);
				if (t->open && !t->converse && !t->handed)
					prompt(t);
			}
			continue;
		}
		if (b < 32 || b > 126)
			continue;
		if (t->len + 1u < sizeof t->line) {
			t->line[t->len++] = (char)b;
			char e[2] = { (char)b, 0 };
			if (!t->no_echo)
				put(t, e);	// echo
		}
	}
}

void pkt_term_link_data(pkt_term_t *t, const uint8_t *data, size_t n)
{
	if (!t->open)
		return;
	size_t from = 0;
	for (size_t i = 0; i < n; i++) {
		if (data[i] == '\r') {
			t->ops->write((const char *)data + from, i - from, t->ctx);
			put(t, "\r\n");
			from = i + 1;
		}
	}
	if (from < n)
		t->ops->write((const char *)data + from, n - from, t->ctx);
}

void pkt_term_poll(pkt_term_t *t)
{
	bool c = mine(t);	// a client on the radio (Frames) holding the link: not ours, no converse on it
	if (c && !t->was_connected) {
		t->converse = t->open;	// connected: what is typed goes to the link (TNC2's auto converse)
	} else if (!c && t->was_connected && t->open) {
		t->converse = false;
		t->len = 0;
		put(t, "\r\n");
		prompt(t);
	}
	t->was_connected = c;
}
