// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A chat client on a serial terminal (pkt_cterm.h)
#include "pkt_cterm.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define HISTORY_SHOWN	10u	// an opened chat's newest, shown at once (/history for more)
#define HISTORY_ROOM	360u	// the port's room a history line waits for (a message, its decoration, the prompt)
#define SIZE_IDLE_MS	15000u	// nothing typed for this long: the terminal's size asked again (a resize goes unsaid)
#define SIZE_EVERY_MS	15000u

// Text building without printf (it would pull a whole formatter into the image): append s, a number
static size_t cat(char *d, size_t cap, size_t n, const char *s)
{
	while (*s && n + 1u < cap)
		d[n++] = *s++;
	if (cap)
		d[n < cap ? n : cap - 1u] = 0;
	return n;
}

static size_t cat_u(char *d, size_t cap, size_t n, unsigned v)
{
	char t[11];
	size_t k = 0;
	do {
		t[k++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && k < sizeof t);
	char r[12];
	size_t m = 0;
	while (k)
		r[m++] = t[--k];
	r[m] = 0;
	return cat(d, cap, n, r);
}

static void out(pkt_cterm_t *t, const char *s, size_t n)
{
	if (n)
		(void)t->ops->write(s, n, t->ctx);
}

static void put(pkt_cterm_t *t, const char *s)
{
	out(t, s, strlen(s));
}

// Text as the look allows: ANSI as is (UTF-8); plain ASCII, a character past it one '?', control characters dropped
static void put_text(pkt_cterm_t *t, const char *s)
{
	if (t->ansi) {
		const char *p = s;
		while (*p) {
			const char *q = p;
			while (*q && (unsigned char)*q >= 0x20)
				q++;
			out(t, p, (size_t)(q - p));	// up to a control character, which is left out (no escapes from WPS)
			p = *q ? q + 1 : q;
		}
		return;
	}
	char buf[64];
	size_t n = 0;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
		if (*p >= 0x80 && *p < 0xC0)
			continue;			// a character's continuation: its '?' went with the first byte
		char c = *p >= 0x80 ? '?' : *p < 0x20 || *p == 0x7F ? 0 : (char)*p;
		if (c == 0)
			continue;
		buf[n++] = c;
		if (n == sizeof buf) {
			out(t, buf, n);
			n = 0;
		}
	}
	out(t, buf, n);
}

static void sgr(pkt_cterm_t *t, const char *code)
{
	if (!t->ansi)
		return;
	put(t, "\x1b[");
	put(t, code);
	put(t, "m");
}

static void history_more(pkt_cterm_t *t);

uint8_t pkt_cterm_xterm256(uint32_t rgb)
{
	static const uint8_t level[6] = { 0, 95, 135, 175, 215, 255 };
	int c[3] = { (int)(rgb >> 16 & 0xFF), (int)(rgb >> 8 & 0xFF), (int)(rgb & 0xFF) };
	int q[3];
	long cube = 0;
	for (int i = 0; i < 3; i++) {
		int best = 0;
		for (int k = 1; k < 6; k++)
			if (abs(level[k] - c[i]) < abs(level[best] - c[i]))
				best = k;
		q[i] = best;
		cube += (long)(level[best] - c[i]) * (level[best] - c[i]);
	}
	int avg = (c[0] + c[1] + c[2]) / 3;
	int g = avg < 8 ? 0 : avg > 238 ? 23 : (avg - 8) / 10;
	int gl = 8 + g * 10;
	long gray = 0;
	for (int i = 0; i < 3; i++)
		gray += (long)(gl - c[i]) * (gl - c[i]);
	return gray < cube ? (uint8_t)(232 + g) : (uint8_t)(16 + 36 * q[0] + 6 * q[1] + q[2]);
}

static void color_on(pkt_cterm_t *t, const char *call)
{
	if (!t->ansi || t->ops->color == NULL)
		return;
	uint32_t rgb = t->ops->color(call, t->ctx);
	if (rgb == PKT_CTERM_COLOR_NONE)
		return;
	char code[16];
	cat_u(code, sizeof code, cat(code, sizeof code, 0, "38;5;"), pkt_cterm_xterm256(rgb));
	sgr(t, code);
}

// "#packet-general", "G4XYZ", "APRS Chat"
static void label(pkt_cterm_t *t, uint8_t id, char *outp, size_t cap)
{
	pkt_cterm_chat_t c;
	outp[0] = 0;
	if (id == PKT_CTERM_NONE || !t->ops->chat(id, &c, t->ctx))
		return;
	cat(outp, cap, cat(outp, cap, 0, c.kind == PKT_CTERM_CHANNEL ? "#" : ""), c.name);
}

static void prompt_only(pkt_cterm_t *t)
{
	char l[PKT_CTERM_NAME + 2];
	label(t, t->cur, l, sizeof l);
	if (t->ansi) {
		sgr(t, "1");
		if (t->cur != PKT_CTERM_NONE) {
			pkt_cterm_chat_t c;
			if (t->ops->chat(t->cur, &c, t->ctx) && c.kind == PKT_CTERM_DM)
				color_on(t, c.name);
		}
		put(t, l[0] ? l : "chat");
		put(t, "> ");
		sgr(t, "0");
	} else {
		put(t, l[0] ? l : "chat");
		put(t, "> ");
	}
}

void pkt_cterm_prompt(pkt_cterm_t *t)
{
	if (!t->open || t->hist_id != PKT_CTERM_NONE)
		return;		// history still going: the prompt follows it
	prompt_only(t);
	out(t, t->line, t->len);
	t->prompted = true;
}

// Clear the prompt's line for something printed above it: ANSI rubs it out; plain starts a new line
static bool above(pkt_cterm_t *t)
{
	if (!t->prompted)
		return false;	// mid-command or mid-history: nothing to clear, nothing to put back
	put(t, t->ansi ? "\r\x1b[K" : "\r\n");
	t->prompted = false;
	return true;
}

void pkt_cterm_say(pkt_cterm_t *t, const char *text)
{
	if (!t->open)
		return;
	bool back = above(t);
	if (t->ansi)
		sgr(t, "36");
	put_text(t, text);
	sgr(t, "0");
	put(t, "\r\n");
	if (back)
		pkt_cterm_prompt(t);	// else the command that asked puts it back
}

// One message: "14:05 G4XYZ: text", with the chat's name first when it isn't the open one
static void show_msg(pkt_cterm_t *t, uint8_t id, const pkt_cterm_msg_t *m)
{
	// A correspondent's own message, their chat not open: "(direct)" after the name, not the name twice
	pkt_cterm_chat_t c;
	bool direct = id != t->cur && t->ops->chat(id, &c, t->ctx) && c.kind == PKT_CTERM_DM && strcmp(c.name, m->from) == 0;
	if (id != t->cur && !direct) {
		char l[PKT_CTERM_NAME + 2];
		label(t, id, l, sizeof l);
		if (t->ansi) {
			sgr(t, "1");
			put_text(t, l);
			sgr(t, "0");
			put(t, " ");
		} else {
			put(t, "[");
			put_text(t, l);
			put(t, "] ");
		}
	}
	char when[16];
	when[0] = 0;
	if (t->ops->when != NULL && m->ts_ms > 0)
		t->ops->when(m->ts_ms, when, sizeof when, t->ctx);
	if (when[0]) {
		sgr(t, "2");
		put(t, when);
		sgr(t, "0");
		put(t, " ");
	}
	color_on(t, m->from);
	put_text(t, m->from);
	sgr(t, "0");
	if (direct) {
		sgr(t, "2");
		put(t, " (direct)");
		sgr(t, "0");
	}
	put(t, ": ");
	put_text(t, m->text);
	if (m->flags & (PKT_CTERM_LATE | PKT_CTERM_WAITING)) {
		sgr(t, "2");
		put(t, m->flags & PKT_CTERM_LATE ? " (earlier)" : " (sending)");
		sgr(t, "0");
	}
	put(t, "\r\n");
}

void pkt_cterm_incoming(pkt_cterm_t *t, uint8_t id, const pkt_cterm_msg_t *m)
{
	if (!t->open || (t->hist_id != PKT_CTERM_NONE && id == t->hist_id))
		return;		// that chat's history is being printed: it comes with it
	bool back = above(t);
	show_msg(t, id, m);
	if (id == t->cur)
		t->ops->read(id, t->ctx);
	if (back)
		pkt_cterm_prompt(t);
}

// --- The status bar (ANSI, the terminal's size known) ---

static void put_u(pkt_cterm_t *t, unsigned v)
{
	char b[12];
	cat_u(b, sizeof b, 0, v);
	put(t, b);
}

static void goto_row(pkt_cterm_t *t, unsigned row)
{
	put(t, "\x1b[");
	put_u(t, row);
	put(t, ";1H");
}

// Ask the size: to the far corner and back, its position there (the size), then where the cursor really is
static void ask_size(pkt_cterm_t *t)
{
	if (!t->ansi)
		return;
	t->asked_ms = t->now_ms;
	t->want = 2;
	put(t, "\x1b" "7\x1b[999;999H\x1b[6n\x1b" "8\x1b[6n");
}

// " #packet-general | M0ABC 2  #packet-tech 1 | Online "
static void bar_text(pkt_cterm_t *t, char *s, size_t cap)
{
	size_t n = 0;
	char l[PKT_CTERM_NAME + 2];
	label(t, t->cur, l, sizeof l);
	n = cat(s, cap, cat(s, cap, cat(s, cap, 0, " "), l[0] ? l : "chat"), " ");
	uint8_t ids[PKT_CTERM_CHATS];
	uint8_t k = t->ops->list(ids, sizeof ids, t->ctx);
	bool any = false;
	for (uint8_t i = 0; i < k && n + 1 < cap; i++) {
		pkt_cterm_chat_t c;
		if (ids[i] == t->cur || !t->ops->chat(ids[i], &c, t->ctx) || c.unread == 0)
			continue;
		n = cat(s, cap, n, any ? "  " : "| ");
		n = cat(s, cap, n, c.kind == PKT_CTERM_CHANNEL ? "#" : "");
		n = cat(s, cap, n, c.name);
		n = cat_u(s, cap, cat(s, cap, n, " "), c.unread);
		any = true;
	}
	if (t->ops->status != NULL && n + 4 < cap) {
		char st[32];
		st[0] = 0;
		t->ops->status(st, sizeof st, t->ctx);
		if (st[0])
			n = cat(s, cap, cat(s, cap, cat(s, cap, n, any ? " " : ""), "| "), st);
	}
}

static uint32_t checksum(const char *s, uint32_t h)
{
	for (; *s; s++)
		h = (h ^ (uint8_t)*s) * 16777619u;
	return h;
}

static void bar_draw(pkt_cterm_t *t)
{
	if (!t->ansi || t->rows < 3 || t->cols < 10)
		return;
	char s[200];
	bar_text(t, s, sizeof s);
	t->bar_sig = checksum(s, 2166136261u ^ t->rows ^ (uint32_t)t->cols << 16);
	put(t, "\x1b" "7");
	goto_row(t, t->rows);
	put(t, "\x1b[0;7m");
	// Cut to the width (characters, not bytes: a name may be UTF-8), the rest of the row filled
	unsigned w = 0;
	const char *p = s;
	while (*p && w < t->cols) {
		const char *q = p + 1;
		while (((uint8_t)*q & 0xC0) == 0x80)
			q++;
		out(t, p, (size_t)(q - p));
		p = q;
		w++;
	}
	for (; w < t->cols; w++)
		put(t, " ");
	put(t, "\x1b[0m\x1b" "8");
}

// The bar off: the whole screen scrolls again, its row cleared
static void bar_off(pkt_cterm_t *t)
{
	if (t->rows == 0)
		return;
	put(t, "\x1b" "7\x1b[r");	// the cursor saved first: clearing the region sends it home
	goto_row(t, t->rows);
	put(t, "\x1b[2K\x1b" "8");
	t->rows = t->cols = 0;
	t->bar_sig = 0;
}

// Both reports in: the size and the cursor's row. The region above the bar set (anew when the size changed), the
// cursor kept off the bar's row, the prompt put back if it was there, the bar drawn
static void size_known(pkt_cterm_t *t, unsigned rows, unsigned cols, unsigned row)
{
	if (rows < 3 || cols < 10 || rows > 999 || cols > 999)
		return;
	bool prompted = t->prompted;
	if (rows != t->rows || cols != t->cols) {
		bar_off(t);
		t->rows = (uint16_t)rows;
		t->cols = (uint16_t)cols;
		if (row >= rows)
			put(t, "\r\n");	// the line there goes up a row, clear of the bar
		put(t, "\x1b" "7\x1b[1;");
		put_u(t, rows - 1u);
		put(t, "r\x1b" "8");		// the region (which homes the cursor), the cursor back where it was
		if (row >= rows)
			put(t, "\x1b[A");
		if (prompted) {
			put(t, "\r\x1b[K");
			t->prompted = false;
			pkt_cterm_prompt(t);
		}
	}
	bar_draw(t);
}

static void csi_end(pkt_cterm_t *t, uint8_t final)
{
	t->csi[t->csi_len] = 0;
	t->csi_len = 0;
	if (final != 'R' || t->want == 0)
		return;
	char *end;
	unsigned long a = strtoul(t->csi, &end, 10), b = *end == ';' ? strtoul(end + 1, NULL, 10) : 0;
	if (t->want == 2) {
		t->rows_seen = (uint16_t)a;
		t->cols_seen = (uint16_t)b;
		t->want = 1;
	} else {
		t->want = 0;
		size_known(t, t->rows_seen, t->cols_seen, (unsigned)a);
	}
}

static void history(pkt_cterm_t *t, uint8_t id, uint8_t n)
{
	uint8_t total = t->ops->count(id, t->ctx);
	if (total == 0) {
		put(t, "(no messages yet)\r\n");
		pkt_cterm_prompt(t);
		return;
	}
	t->hist_id = id;
	t->hist_end = total;
	t->hist_k = total > n ? (uint8_t)(total - n) : 0;
	history_more(t);
}

static void open_chat(pkt_cterm_t *t, uint8_t id)
{
	t->hist_id = PKT_CTERM_NONE;
	t->cur = id;
	ask_size(t);	// a full redraw: the size again (the bar follows the chat)
	char l[PKT_CTERM_NAME + 2];
	label(t, id, l, sizeof l);
	pkt_cterm_chat_t c;
	(void)t->ops->chat(id, &c, t->ctx);
	if (t->ansi) {
		put(t, "\r\n");
		sgr(t, "1;7");
		put(t, " ");
		put_text(t, l);
		if (c.detail[0]) {
			put(t, " (");
			put_text(t, c.detail);
			put(t, ")");
		}
		put(t, " ");
		sgr(t, "0");
		put(t, "\r\n");
	} else {
		put(t, "\r\n-- ");
		put_text(t, l);
		if (c.detail[0]) {
			put(t, " (");
			put_text(t, c.detail);
			put(t, ")");
		}
		put(t, " --\r\n");
	}
	t->ops->read(id, t->ctx);
	history(t, id, HISTORY_SHOWN);
}

static void history_more(pkt_cterm_t *t)
{
	if (!t->open || t->hist_id == PKT_CTERM_NONE)
		return;
	while (t->ops->room(t->ctx) >= HISTORY_ROOM) {
		uint8_t total = t->ops->count(t->hist_id, t->ctx);
		if (total > t->hist_end)
			t->hist_end = total;	// one came in meanwhile: it goes in its place
		if (t->hist_k >= t->hist_end || t->hist_k >= total) {
			t->hist_id = PKT_CTERM_NONE;
			pkt_cterm_prompt(t);
			return;
		}
		pkt_cterm_msg_t m;
		if (t->ops->message(t->hist_id, t->hist_k, &m, t->ctx)) {
			uint8_t keep = t->cur;
			t->cur = t->hist_id;	// no chat name: it's the open one's
			show_msg(t, t->hist_id, &m);
			t->cur = keep;
		}
		t->hist_k++;
	}
}

void pkt_cterm_poll(pkt_cterm_t *t, uint32_t now_ms)
{
	t->now_ms = now_ms;
	if (!t->open)
		return;
	history_more(t);
	if (!t->ansi)
		return;
	bool idle = t->hist_id == PKT_CTERM_NONE && t->len == 0 && now_ms - t->typed_ms >= SIZE_IDLE_MS;
	if (idle && now_ms - t->asked_ms >= SIZE_EVERY_MS)
		ask_size(t);	// a resize goes unsaid on a serial line
	if (t->rows != 0 && t->ops->room(t->ctx) >= 300u) {
		char s[200];
		bar_text(t, s, sizeof s);
		if (checksum(s, 2166136261u ^ t->rows ^ (uint32_t)t->cols << 16) != t->bar_sig)
			bar_draw(t);
	}
}

static void list_chats(pkt_cterm_t *t)
{
	uint8_t ids[PKT_CTERM_CHATS];
	uint8_t n = t->ops->list(ids, sizeof ids, t->ctx);
	if (n == 0) {
		put(t, "No chats yet\r\n");
		return;
	}
	for (uint8_t i = 0; i < n; i++) {
		pkt_cterm_chat_t c;
		if (!t->ops->chat(ids[i], &c, t->ctx))
			continue;
		char num[8];
		size_t k = cat(num, sizeof num, 0, i + 1u < 10u ? " " : "");
		k = cat_u(num, sizeof num, k, i + 1u);
		cat(num, sizeof num, k, ids[i] == t->cur ? "* " : "  ");
		put(t, num);
		if (c.kind == PKT_CTERM_DM)
			color_on(t, c.name);
		if (c.kind == PKT_CTERM_CHANNEL)
			put(t, "#");
		put_text(t, c.name);
		sgr(t, "0");
		if (c.detail[0]) {
			put(t, " (");
			put_text(t, c.detail);
			put(t, ")");
		}
		if (c.unread) {
			char u[16];
			cat(u, sizeof u, cat_u(u, sizeof u, cat(u, sizeof u, 0, "  "), c.unread), " new");
			sgr(t, "1");
			put(t, u);
			sgr(t, "0");
		}
		put(t, "\r\n");
	}
}

// The first chat with something unread after the open one (in the order shown), wrapping
static uint8_t next_unread(pkt_cterm_t *t)
{
	uint8_t ids[PKT_CTERM_CHATS];
	uint8_t n = t->ops->list(ids, sizeof ids, t->ctx), from = 0;
	for (uint8_t i = 0; i < n; i++)
		if (ids[i] == t->cur)
			from = (uint8_t)(i + 1u);
	for (uint8_t k = 0; k < n; k++) {
		uint8_t id = ids[(from + k) % n];
		pkt_cterm_chat_t c;
		if (t->ops->chat(id, &c, t->ctx) && c.unread)
			return id;
	}
	return PKT_CTERM_NONE;
}

static void help(pkt_cterm_t *t)
{
	put(t, "Type a line to send it to the open chat. Commands:\r\n"
	       "  /chats (/c)          the chats, numbered, with what's new\r\n"
	       "  /open N|NAME (/o)    open a chat: its number, #channel, a callsign\r\n"
	       "  /next (/n)           the next chat with something new\r\n"
	       "  /history [N] (/h)    the open chat's last N messages (20)\r\n"
	       "  /ansi on|off         colors and UTF-8, or plain ASCII\r\n"
	       "  /redraw (Ctrl-L)     the screen again (after resizing the window)\r\n"
	       "  /quit (/q, Ctrl-C)   back to the TNC prompt\r\n");
	if (t->ops->help != NULL)
		t->ops->help(t, t->ctx);
}

// Ctrl-L, /redraw: ANSI clears the screen, sets the bar up again and shows the open chat afresh; plain a new prompt
static void redraw(pkt_cterm_t *t)
{
	if (t->ansi) {
		bar_off(t);
		put(t, "\x1b[2J\x1b[H");
		t->prompted = false;
		if (t->cur != PKT_CTERM_NONE) {
			open_chat(t, t->cur);
			return;
		}
		ask_size(t);
	} else {
		put(t, "\r\n");
		t->prompted = false;
	}
	pkt_cterm_prompt(t);
}

static bool is(const char *w, const char *full, size_t min)
{
	size_t n = strlen(w);
	return n >= min && n <= strlen(full) && strncmp(w, full, n) == 0;
}

static void command(pkt_cterm_t *t, char *s)
{
	char *args = s;
	while (*args && *args != ' ')
		args++;
	if (*args)
		*args++ = 0;
	while (*args == ' ')
		args++;
	for (char *p = s; *p; p++)
		*p = (char)toupper((unsigned char)*p);
	if (is(s, "HISTORY", 1)) {
		if (t->cur == PKT_CTERM_NONE) {
			put(t, "?No chat open (/chats, /open)\r\n");
		} else {
			unsigned long n = *args ? strtoul(args, NULL, 10) : 20u;
			history(t, t->cur, (uint8_t)(n == 0 || n > 255 ? 255 : n));
			return;
		}
	} else if (is(s, "HELP", 2) || strcmp(s, "?") == 0) {
		help(t);
	} else if (is(s, "CHATS", 1)) {
		list_chats(t);
	} else if (is(s, "OPEN", 1)) {
		uint8_t id = PKT_CTERM_NONE;
		char *end;
		unsigned long k = strtoul(args, &end, 10);
		if (*args && *end == 0) {
			uint8_t ids[PKT_CTERM_CHATS];
			uint8_t n = t->ops->list(ids, sizeof ids, t->ctx);
			if (k >= 1 && k <= n)
				id = ids[k - 1u];
		} else if (*args) {
			id = t->ops->find(args, t->ctx);
		}
		if (id == PKT_CTERM_NONE) {
			put(t, *args ? "?No such chat (/chats)\r\n" : "?Open which (/chats)\r\n");
		} else {
			open_chat(t, id);
			return;		// its history prints the prompt
		}
	} else if (is(s, "NEXT", 1)) {
		uint8_t id = next_unread(t);
		if (id == PKT_CTERM_NONE) {
			put(t, "No new messages\r\n");
		} else {
			open_chat(t, id);
			return;
		}
	} else if (is(s, "REDRAW", 3)) {
		redraw(t);
		return;
	} else if (is(s, "ANSI", 4)) {
		bool on = strcmp(args, "on") == 0 || strcmp(args, "ON") == 0 ? true :
			  strcmp(args, "off") == 0 || strcmp(args, "OFF") == 0 ? false : !t->ansi;
		if (!on)
			bar_off(t);
		t->ansi = on;
		if (on)
			ask_size(t);
		if (t->ops->ansi != NULL)
			t->ops->ansi(on, t->ctx);
		put(t, on ? "ANSI on: colors and UTF-8\r\n" : "ANSI off: plain ASCII\r\n");
	} else if (is(s, "QUIT", 1) || is(s, "EXIT", 4)) {
		bar_off(t);
		sgr(t, "0");
		put(t, "Bye\r\n");
		t->open = false;
		t->ops->quit(t->ctx);
		return;
	} else if (t->ops->command == NULL || !t->ops->command(t, s, args, t->ctx)) {
		put(t, "?No such command (/help)\r\n");
	}
	pkt_cterm_prompt(t);
}

static void submit(pkt_cterm_t *t)
{
	put(t, "\r\n");
	t->prompted = false;
	char *s = t->work;
	memcpy(s, t->line, t->len);
	s[t->len] = 0;
	t->len = 0;
	char *p = s;
	while (*p == ' ')
		p++;
	if (*p == '/') {
		command(t, p + 1);
		return;
	}
	if (*p == 0) {
		pkt_cterm_prompt(t);
		return;
	}
	if (t->cur == PKT_CTERM_NONE) {
		put(t, "?No chat open (/chats, /open)\r\n");
	} else if (t->ops->send(t->cur, p, t->ctx)) {
		// Ours as sent: the chat's newest of ours (the source stamped it)
		uint8_t n = t->ops->count(t->cur, t->ctx);
		for (uint8_t k = n; k > 0; k--) {
			pkt_cterm_msg_t m;
			if (t->ops->message(t->cur, (uint8_t)(k - 1u), &m, t->ctx) && (m.flags & PKT_CTERM_OURS)) {
				if (t->ansi) {	// over the line as typed (plain: the typed line stays, as a teletype's)
					put(t, "\x1b[A\r\x1b[K");
					show_msg(t, t->cur, &m);
				}
				break;
			}
		}
	}
	pkt_cterm_prompt(t);
}

void pkt_cterm_init(pkt_cterm_t *t, const pkt_cterm_ops_t *ops, void *ctx, bool ansi)
{
	memset(t, 0, sizeof *t);
	t->ops = ops;
	t->ctx = ctx;
	t->ansi = ansi;
	t->cur = PKT_CTERM_NONE;
	t->hist_id = PKT_CTERM_NONE;
}

void pkt_cterm_open(pkt_cterm_t *t)
{
	t->open = true;
	t->len = 0;
	t->esc = 0;
	t->prompted = false;
	t->hist_id = PKT_CTERM_NONE;
	t->rows = t->cols = 0;
	t->want = 0;
	t->bar_sig = 0;
	t->typed_ms = t->now_ms;
	put(t, t->ansi ? "\x1b[2J\x1b[H" : "\r\n");	// ANSI: a clean screen, the bar at its foot once the size is known
	sgr(t, "1");
	put(t, "PACKET/P chat");
	sgr(t, "0");
	put(t, ". /help for the commands, /quit to leave.\r\n");
	list_chats(t);
	uint8_t id = t->cur;
	if (id == PKT_CTERM_NONE || !t->ops->chat(id, &(pkt_cterm_chat_t){ 0 }, t->ctx)) {
		id = next_unread(t);
		if (id == PKT_CTERM_NONE) {
			uint8_t ids[1];
			if (t->ops->list(ids, 1, t->ctx) == 1)
				id = ids[0];
		}
	}
	if (id == PKT_CTERM_NONE) {
		t->cur = PKT_CTERM_NONE;
		ask_size(t);
		pkt_cterm_prompt(t);
	} else {
		open_chat(t, id);
	}
}

void pkt_cterm_input(pkt_cterm_t *t, const uint8_t *buf, size_t n)
{
	for (size_t i = 0; i < n && t->open; i++) {
		uint8_t b = buf[i];
		if (t->esc == 1) {
			t->esc = b == '[' ? 2 : 0;
			continue;
		}
		if (t->esc == 2) {
			if (b >= 0x40 && b <= 0x7E) {
				t->esc = 0;
				csi_end(t, b);
			} else if (((b >= '0' && b <= '9') || b == ';') && t->csi_len < sizeof t->csi - 1u) {
				t->csi[t->csi_len++] = (char)b;
			}
			continue;
		}
		bool was_cr = t->cr;
		t->cr = b == '\r';
		if (b != 0x1B)
			t->typed_ms = t->now_ms;	// a person typing (a report starts with ESC)
		if (b == 0x1B) {
			t->esc = 1;
			t->csi_len = 0;
		} else if (b == 0x0C) {	// Ctrl-L
			redraw(t);
		} else if (b == 0x03) {
			char q[] = "QUIT";
			put(t, "\r\n");
			t->prompted = false;
			t->len = 0;
			command(t, q);
		} else if (b == '\r' || b == '\n') {
			if (b == '\n' && was_cr)
				continue;
			submit(t);
		} else if (b == 0x08 || b == 0x7F) {
			if (t->len) {
				do
					t->len--;
				while (t->len && ((uint8_t)t->line[t->len] & 0xC0) == 0x80);
				put(t, "\b \b");
			}
		} else if (b == 0x15) {	// Ctrl-U
			t->len = 0;
			if (above(t))
				pkt_cterm_prompt(t);
		} else if (b >= 0x20 && t->len < PKT_CTERM_LINE) {
			t->line[t->len++] = (char)b;
			if (t->ansi || b < 0x80)
				out(t, (const char *)&b, 1);
			else if (b >= 0xC0)
				put(t, "?");
		}
	}
}
