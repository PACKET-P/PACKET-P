// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The serial chat client (src/pkt/pkt_cterm.c) on a fake source: a channel, a correspondent and APRS Chat. The
// greeting and the chats, opening by number and by name, history paced by the port's room, sending, a message in
// while a line is typed, the two looks (plain: ASCII only, no escapes; ANSI: colors), /next, the source's own
// commands, line editing, escape sequences ignored, Ctrl-C.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_cterm.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

typedef struct {
	char from[12], text[96];
	int64_t ts;
	uint8_t flags;
} msg_t;

static struct {
	char out[16384];
	size_t n;
	size_t room;
	pkt_cterm_chat_t chats[3];
	msg_t msgs[3][24];
	uint8_t nmsg[3];
	int quits, ansi_saved, reads;
	char cmd[16], cmd_args[32];
} f;

static size_t f_write(const char *s, size_t n, void *c)
{
	(void)c;
	if (n > f.room)
		n = f.room;
	if (f.n + n >= sizeof f.out)
		n = sizeof f.out - 1 - f.n;
	memcpy(f.out + f.n, s, n);
	f.n += n;
	f.out[f.n] = 0;
	f.room -= n;
	return n;
}
static size_t f_room(void *c) { (void)c; return f.room; }
static uint8_t f_list(uint8_t *ids, uint8_t max, void *c)
{
	(void)c;
	uint8_t n = 0;
	for (uint8_t i = 0; i < 3 && n < max; i++)
		ids[n++] = i;
	return n;
}
static bool f_chat(uint8_t id, pkt_cterm_chat_t *o, void *c) { (void)c; if (id > 2) return false; *o = f.chats[id]; return true; }
static uint8_t f_count(uint8_t id, void *c) { (void)c; return f.nmsg[id]; }
static bool f_message(uint8_t id, uint8_t k, pkt_cterm_msg_t *o, void *c)
{
	(void)c;
	if (k >= f.nmsg[id])
		return false;
	o->from = f.msgs[id][k].from;
	o->text = f.msgs[id][k].text;
	o->ts_ms = f.msgs[id][k].ts;
	o->flags = f.msgs[id][k].flags;
	return true;
}
static void add(uint8_t id, const char *from, const char *text, int64_t ts, uint8_t flags)
{
	msg_t *m = &f.msgs[id][f.nmsg[id]++];
	snprintf(m->from, sizeof m->from, "%s", from);
	snprintf(m->text, sizeof m->text, "%s", text);
	m->ts = ts;
	m->flags = flags;
}
static bool f_send(uint8_t id, const char *text, void *c) { (void)c; add(id, "2E0SIP", text, 1796911999000, PKT_CTERM_OURS); return true; }
static void f_read(uint8_t id, void *c) { (void)c; f.chats[id].unread = 0; f.reads++; }
static uint8_t f_find(const char *name, void *c)
{
	(void)c;
	if (strcmp(name, "#packet-general") == 0 || strcmp(name, "packet-general") == 0)
		return 0;
	if (strcmp(name, "g4xyz") == 0 || strcmp(name, "G4XYZ") == 0)
		return 1;
	if (strcmp(name, "aprs") == 0)
		return 2;
	return PKT_CTERM_NONE;
}
static void f_when(int64_t ms, char *o, size_t cap, void *c) { (void)c; snprintf(o, cap, "%02d:%02d", (int)(ms / 3600000 % 24), (int)(ms / 60000 % 60)); }
static uint32_t f_color(const char *call, void *c) { (void)c; return strcmp(call, "G4XYZ") == 0 ? 0xFFA040u : PKT_CTERM_COLOR_NONE; }
static bool f_command(pkt_cterm_t *t, const char *name, const char *args, void *c)
{
	(void)c;
	if (strcmp(name, "CONNECT") != 0)
		return false;
	snprintf(f.cmd, sizeof f.cmd, "%s", name);
	snprintf(f.cmd_args, sizeof f.cmd_args, "%s", args);
	pkt_cterm_say(t, "Connecting");
	return true;
}
static void f_ansi(bool on, void *c) { (void)c; f.ansi_saved = on ? 1 : 2; }
static void f_quit(void *c) { (void)c; f.quits++; }
static const pkt_cterm_ops_t ops = { f_write, f_room, f_list, f_chat, f_count, f_message, f_send, f_read, f_find,
				     f_when, f_color, f_command, NULL, f_ansi, f_quit, NULL };

static pkt_cterm_t t;

static void clear(void) { f.n = 0; f.out[0] = 0; }
static void type(const char *s) { pkt_cterm_input(&t, (const uint8_t *)s, strlen(s)); }
static bool has(const char *s) { return strstr(f.out, s) != NULL; }
static bool ascii_only(void)
{
	for (size_t i = 0; i < f.n; i++)
		if ((unsigned char)f.out[i] >= 0x80 || f.out[i] == 0x1b)
			return false;
	return true;
}

int main(void)
{
	f.room = 100000;
	f.chats[0] = (pkt_cterm_chat_t){ PKT_CTERM_CHANNEL, "packet-general", "", 2 };
	f.chats[1] = (pkt_cterm_chat_t){ PKT_CTERM_DM, "G4XYZ", "Sue", 0 };
	f.chats[2] = (pkt_cterm_chat_t){ PKT_CTERM_GROUP, "APRS Chat", "", 0 };
	for (int i = 0; i < 14; i++) {
		char s[32];
		snprintf(s, sizeof s, "post %d", i);
		add(0, i % 2 ? "M0ABC" : "G4XYZ", s, 1796911000000 + i * 60000, 0);
	}
	add(0, "G4XYZ", "Loud and clear \xf0\x9f\x91\x8d caf\xc3\xa9", 1796911900000, PKT_CTERM_LATE);
	add(1, "G4XYZ", "73 and thanks", 1796830000000, 0);

	// Plain: the greeting, the chats with what's new, the first with something new opened at its last 10
	pkt_cterm_init(&t, &ops, NULL, false);
	pkt_cterm_open(&t);
	CHECK(has("PACKET/P chat") && has(" 1  #packet-general  2 new") && has(" 2  G4XYZ (Sue)") && has(" 3  APRS Chat"));
	CHECK(has("-- #packet-general --") && !has("post 4\r") && has("post 5") && has("post 13"));
	CHECK(has(" G4XYZ: Loud and clear ? caf? (earlier)"));	// plain: '?' a character past ASCII
	CHECK(ascii_only() && f.chats[0].unread == 0);
	CHECK(f.n >= 17 && memcmp(f.out + f.n - 17, "#packet-general> ", 17) == 0);

	// Sending: to the open chat (plain: the typed line stays, nothing printed again)
	clear();
	type("Hello all\r\n");
	CHECK(f.nmsg[0] == 16 && strcmp(f.msgs[0][15].text, "Hello all") == 0);
	CHECK(has("Hello all\r\n#packet-general> ") && !has("2E0SIP:"));

	// A message in while a line is half typed: above it (plain: a new line), the line put back
	clear();
	type("hal");
	pkt_cterm_msg_t in = { "G4XYZ", "Are you there?", 1796912000000, 0 };
	add(1, in.from, in.text, in.ts_ms, 0);
	f.chats[1].unread = 1;
	pkt_cterm_incoming(&t, 1, &in);
	CHECK(has("hal\r\n") && has("G4XYZ (direct): Are you there?\r\n#packet-general> hal"));
	// Backspace takes the last character; Ctrl-U the line
	clear();
	type("\x7f\x7f\x7f");
	CHECK(t.len == 0 && has("\b \b"));

	// /next: the correspondent with the new one; by number; by name; a bad one
	clear();
	type("/n\r");
	CHECK(t.cur == 1 && has("-- G4XYZ (Sue) --") && has("Are you there?") && f.chats[1].unread == 0);
	clear();
	type("/open 3\r");
	CHECK(t.cur == 2 && has("-- APRS Chat --") && has("(no messages yet)"));
	clear();
	type("/o #packet-general\r");
	CHECK(t.cur == 0);
	clear();
	type("/open nowhere\r");
	CHECK(has("?No such chat") && t.cur == 0);
	clear();
	type("/frob\r");
	CHECK(has("?No such command"));
	// The source's own command, its answer
	clear();
	type("/connect\r");
	CHECK(strcmp(f.cmd, "CONNECT") == 0 && has("Connecting"));

	// History paced by the port's room: none printed until there is room, then the rest
	clear();
	f.room = 100;
	type("/h 5\r");
	size_t before = f.n;
	CHECK(t.hist_id == 0 && !has("post 13"));
	f.room = 100000;
	pkt_cterm_poll(&t, 0);
	CHECK(f.n > before && has("post 13") && has("Hello all") && t.hist_id == PKT_CTERM_NONE);

	// ANSI: colors (G4XYZ's 0xFFA040 the cube's 215), UTF-8 as is, a message in rubs the prompt's line out
	clear();
	type("/ansi on\r");
	CHECK(t.ansi && f.ansi_saved == 1 && has("ANSI on"));
	CHECK(pkt_cterm_xterm256(0xFFA040u) == 215 && pkt_cterm_xterm256(0x808080u) == 244);
	// The status bar: ANSI on asked the size (the far corner's position, then the cursor's); the replies set the
	// region above the bottom row and draw the bar there: the open chat, the others with something new
	CHECK(has("\x1b" "7\x1b[999;999H\x1b[6n\x1b" "8\x1b[6n") && t.want == 2);
	clear();
	f.chats[1].unread = 3;
	type("\x1b[40;120R\x1b[12;1R");
	CHECK(t.rows == 40 && t.cols == 120 && t.want == 0 && t.len == 0);	// the replies aren't typing
	CHECK(has("\x1b[1;39r") && has("\x1b[40;1H\x1b[0;7m #packet-general | G4XYZ 3"));
	// Something new elsewhere: the bar again at the next poll; nothing changed, nothing drawn
	clear();
	f.chats[2].unread = 1;
	pkt_cterm_poll(&t, 1000);
	CHECK(has("\x1b[40;1H\x1b[0;7m #packet-general | G4XYZ 3  APRS Chat 1 "));
	clear();
	pkt_cterm_poll(&t, 2000);
	CHECK(f.n == 0);
	// Idle 15 s: the size asked again; a smaller window: the region again
	pkt_cterm_poll(&t, 20000);
	CHECK(has("\x1b[6n") && t.want == 2);
	clear();
	type("\x1b[30;100R\x1b[30;1R");
	CHECK(t.rows == 30 && has("\x1b[1;29r") && has("\r\n\x1b" "7"));	// the cursor was on the bar's row: moved up
	f.chats[2].unread = 0;
	f.chats[1].unread = 0;
	clear();
	type("/h 1\r");
	CHECK(has("\x1b[38;5;215mG4XYZ\x1b[0m: Loud and clear \xf0\x9f\x91\x8d caf\xc3\xa9") || has("Hello all"));
	clear();
	type("ok");
	pkt_cterm_msg_t in2 = { "G4XYZ", "Still there?", 1796912100000, 0 };
	pkt_cterm_incoming(&t, 1, &in2);
	CHECK(has("\r\x1b[K") && has("\x1b[38;5;215mG4XYZ\x1b[0m\x1b[2m (direct)") && has("> \x1b[0mok"));
	// Sent in ANSI: the typed line replaced by the message as stamped
	clear();
	type("\x15");	// Ctrl-U
	CHECK(t.len == 0);
	type("Morning\r");
	CHECK(has("\x1b[A\r\x1b[K") && has("2E0SIP\x1b[0m: Morning"));
	// Escape sequences (arrow keys) aren't typed
	clear();
	type("\x1b[A\x1b[Dab");
	CHECK(t.len == 2 && memcmp(t.line, "ab", 2) == 0);
	// UTF-8 typed: Backspace takes the whole character
	type("\xc3\xa9");
	CHECK(t.len == 4);
	type("\x08");
	CHECK(t.len == 2);

	// Ctrl-C: /quit
	clear();
	type("\x03");
	CHECK(!t.open && f.quits == 1 && has("Bye") && has("\x1b" "7\x1b[r") && t.rows == 0);	// the bar gone
	type("more");
	CHECK(t.len == 0);	// closed: nothing taken

	printf("test_cterm: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
