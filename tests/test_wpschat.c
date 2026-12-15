// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// WhatsPac chats (src/pkt/pkt_wpschat.c) on WPS's own frames (tests/wps/fixtures): the chats and their order, unread
// counts, the history with our own messages' receipts, presence, the channel directory, the clock handed over, sends
// stamped (none without a time), the baseline kept, keep-alives, unsubscribe.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_wpschat.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static struct {
	bool link_ok;
	uint8_t sent[4096];
	size_t nsent;
	uint64_t clock_ms;
	int64_t time_s;
	uint32_t time_at;
	int saves;
	pkt_wps_base_t saved;
	int notes;
	char note_from[16], note_text[160];
} f;

static bool f_connect(const char *t, void *c) { (void)t; (void)c; return f.link_ok; }
static void f_disconnect(void *c) { (void)c; }
static bool f_send(const uint8_t *d, size_t n, void *c)
{
	(void)c;
	if (f.nsent + n > sizeof f.sent)
		return false;
	memcpy(f.sent + f.nsent, d, n);
	f.nsent += n;
	return true;
}
static uint64_t f_now(void *c) { (void)c; return f.clock_ms; }
static void f_time(int64_t s, uint32_t at, void *c) { (void)c; f.time_s = s; f.time_at = at; }
static void f_save(const pkt_wps_base_t *b, void *c) { (void)c; f.saves++; f.saved = *b; }
static void f_notify(const pkt_wchat_chat_t *ch, const pkt_wchat_msg_t *m, void *c)
{
	(void)ch; (void)c;
	f.notes++;
	snprintf(f.note_from, sizeof f.note_from, "%s", m->from);
	snprintf(f.note_text, sizeof f.note_text, "%s", m->text);
}
static const pkt_wchat_ops_t ops = { f_connect, f_disconnect, f_send, f_now, f_time, f_save, f_notify };

static pkt_wchat_t w;
static uint8_t fx[8192];

static void feed(const char *name, uint32_t now)
{
	char path[256];
	const char *dir = getenv("WPS_FIXTURES");
	snprintf(path, sizeof path, "%s/%s.bin", dir ? dir : "wps/fixtures", name);
	FILE *fp = fopen(path, "rb");
	if (fp == NULL) {
		printf("FAIL no fixture %s\n", path);
		fails++;
		return;
	}
	size_t n = fread(fx, 1, sizeof fx, fp);
	fclose(fp);
	for (size_t i = 0; i < n; i += 61)	// in pieces, as AX.25 frames bring it
		pkt_wchat_rx(&w, fx + i, n - i < 61 ? n - i : 61, now);
}

static bool sent_has(const char *s)
{
	f.sent[f.nsent < sizeof f.sent ? f.nsent : sizeof f.sent - 1] = 0;
	return strstr((const char *)f.sent, s) != NULL;
}

int main(void)
{
	uint32_t now = 1000;
	f.link_ok = true;
	pkt_wchat_init(&w, &ops, NULL);
	w.keepalive_ms = 600000;
	pkt_wps_base_t base = { 0 };
	base.ch[0].cid = 1;
	base.nch = 1;

	// A session through the node; the subscribed channel is a chat from the start
	CHECK(pkt_wchat_open(&w, "M0BPQ", "WPS", "T3EST-7", "Tester", &base, now));
	CHECK(pkt_wchat_find_channel(&w, 1) != PKT_WCHAT_NONE);
	pkt_wchat_poll(&w, true, now += 100);
	pkt_wchat_rx(&w, (const uint8_t *)"Welcome\r", 8, now += 100);
	pkt_wchat_poll(&w, true, now += 1700);
	pkt_wchat_poll(&w, true, now += 3100);
	CHECK(w.wps.state == PKT_WPS_HANDSHAKE);
	CHECK(!pkt_wchat_send(&w, 0, "too early", now));	// not caught up yet

	// The first connect: 15 channels in the directory, the subscribed one named, the time from the self-enquiry
	feed("first_connect", now += 500);
	CHECK(w.ndir == 15);
	uint8_t gen = pkt_wchat_find_channel(&w, 1);
	CHECK(gen != PKT_WCHAT_NONE && strcmp(w.chat[gen].name, "packet-general") == 0);
	feed("ue_self", now += 300);
	CHECK(f.time_s == 1796939477 && f.time_at != 0);
	pkt_wchat_poll(&w, true, now += 2000);
	pkt_wchat_poll(&w, true, now += 1100);
	CHECK(pkt_wchat_ready(&w));
	CHECK(f.saves == 1 && f.saved.lcts > 0);	// the list's timestamp kept at once (the first save)

	// Presence, then live DMs and posts: unread counts, a notification each, the DM's chat made
	feed("presence", now += 100);
	CHECK(w.nonline >= 1);
	f.notes = 0;
	feed("live", now += 100);
	uint8_t dm = pkt_wchat_dm(&w, "m8abc");
	CHECK(dm != PKT_WCHAT_NONE && w.chat[dm].kind == PKT_WCHAT_DM && strcmp(w.chat[dm].call, "M8ABC") == 0);
	CHECK(w.chat[dm].unread == 3 && w.chat[gen].unread == 3 && pkt_wchat_unread(&w) == 6);
	CHECK(f.notes == 6 && strcmp(f.note_from, "M8ABC") == 0);
	const pkt_wchat_msg_t *h[8];
	uint8_t n = pkt_wchat_history(&w, dm, h, 8);
	CHECK(n == 3 && strcmp(h[1]->text, "Caf\xc3\xa9 at 7? :? 73") == 0 && h[0]->ts_ms == 1796939476000);	// the coffee: no glyph
	CHECK(pkt_wchat_history(&w, dm, h, 2) == 2 && h[1]->ts_ms == 1796939478000);	// the newest two
	pkt_wchat_read(&w, dm);
	CHECK(w.chat[dm].unread == 0 && pkt_wchat_unread(&w) == 3);

	CHECK(strcmp(w.chat[dm].name, "Alfred") == 0);	// from the enquiry's answer, before the chat was made

	// The order: channels first, then correspondents
	uint8_t order[PKT_WCHAT_CHATS];
	uint8_t no = pkt_wchat_order(&w, order);
	CHECK(no == 2 && order[0] == gen && order[1] == dm);

	// Sending: none without a time; stamped with the clock; the receipts mark them
	f.clock_ms = 0;
	CHECK(!pkt_wchat_send(&w, dm, "no time", now));
	f.clock_ms = 1796939496500ull;
	f.nsent = 0;
	CHECK(pkt_wchat_send(&w, dm, "Hi Alfred :)", now));
	CHECK(sent_has("\"tc\":\"M8ABC\"") && sent_has("\"ts\":1796939496}"));
	CHECK(sent_has("Hi Alfred \\ud83d\\ude42"));	// the emoticon went as the emoji
	f.clock_ms = 1796939497000ull;
	CHECK(pkt_wchat_send(&w, gen, "Morning all", now));
	CHECK(sent_has("\"t\":\"cp\"") && sent_has("\"ts\":1796939497000"));
	n = pkt_wchat_history(&w, dm, h, 8);
	CHECK(n == 4 && (h[3]->flags & PKT_WCHAT_OURS) && !(h[3]->flags & PKT_WCHAT_ACKED));
	CHECK(strcmp(h[3]->text, "Hi Alfred :)") == 0);	// kept as typed
	feed("receipts", now += 100);
	n = pkt_wchat_history(&w, dm, h, 8);
	CHECK(h[3]->flags & PKT_WCHAT_ACKED);
	n = pkt_wchat_history(&w, gen, h, 8);
	CHECK(n == 4 && (h[3]->flags & PKT_WCHAT_ACKED) && strcmp(h[3]->text, "Morning all") == 0);
	CHECK(w.chat[dm].unread == 0);	// our own don't count

	// One that comes late (a slow path): notified as late, and put in time order, not at the end
	f.notes = 0;
	const char *slow = "{\"t\":\"m\",\"fc\":\"M8ABC\",\"tc\":\"T3EST\",\"m\":\"Sent first\",\"ts\":1796939440}\r";	// 36 s before the first of the others (476), 56 before the newest: past the leeway
	pkt_wchat_rx(&w, (const uint8_t *)slow, strlen(slow), now += 100);
	n = pkt_wchat_history(&w, dm, h, 8);
	CHECK(f.notes == 1 && n == 5);
	if (n == 5) {
		CHECK(strcmp(h[0]->text, "Sent first") == 0 && (h[0]->flags & PKT_WCHAT_LATE));
		CHECK(h[0]->ts_ms <= h[1]->ts_ms && h[1]->ts_ms <= h[2]->ts_ms && h[3]->ts_ms <= h[4]->ts_ms);
		CHECK(strcmp(h[4]->text, "Hi Alfred :)") == 0);	// ours, the newest, still last
	}
	pkt_wchat_read(&w, dm);

	// Clocks differ (PKT_WCHAT_LEEWAY_MS, 30 s): one stamped 31 s before the newest (496) is past it, late, and goes
	// before it, but not before the 478 one it is within 30 s of (arrival order kept); then one stamped 16 s before the
	// newest is inside it: it stays where it came, last, and is not notified as late
	f.notes = 0;
	const char *edge = "{\"t\":\"m\",\"fc\":\"M8ABC\",\"tc\":\"T3EST\",\"m\":\"Edge\",\"ts\":1796939465}\r";
	pkt_wchat_rx(&w, (const uint8_t *)edge, strlen(edge), now += 100);
	n = pkt_wchat_history(&w, dm, h, 8);
	CHECK(n == 6 && strcmp(h[4]->text, "Edge") == 0 && (h[4]->flags & PKT_WCHAT_LATE) && f.notes == 1);
	f.notes = 0;
	const char *near = "{\"t\":\"m\",\"fc\":\"M8ABC\",\"tc\":\"T3EST\",\"m\":\"Near\",\"ts\":1796939480}\r";
	pkt_wchat_rx(&w, (const uint8_t *)near, strlen(near), now += 100);
	n = pkt_wchat_history(&w, dm, h, 8);
	CHECK(n == 7 && strcmp(h[6]->text, "Near") == 0 && !(h[6]->flags & PKT_WCHAT_LATE) && f.notes == 1);
	CHECK(strcmp(h[5]->text, "Hi Alfred :)") == 0);	// ours, 496, before it: the order they came
	pkt_wchat_read(&w, dm);

	// Subscribe: a new channel chat; unsubscribe: it goes, and from the baseline
	feed("subscribe", now += 100);
	uint8_t c3 = pkt_wchat_find_channel(&w, 3);
	CHECK(c3 != PKT_WCHAT_NONE && w.wps.base.nch == 2);
	pkt_wchat_rx(&w, (const uint8_t *)"{\"t\":\"cs\",\"cid\":3,\"s\":0}\r", 25, now += 100);
	CHECK(pkt_wchat_find_channel(&w, 3) == PKT_WCHAT_NONE && w.wps.base.nch == 1);

	// The baseline: kept at most every 10 minutes while it changes, then at a clean close
	int s0 = f.saves;
	pkt_wchat_poll(&w, true, now += 1000);
	CHECK(f.saves == s0);
	f.nsent = 0;
	pkt_wchat_poll(&w, true, now += PKT_WCHAT_SAVE_MS);
	CHECK(f.saves == s0 + 1 && f.saved.lm == 1796939480 && f.saved.nch == 1);
	CHECK(sent_has("\"t\":\"k\""));	// and a keep-alive after 10 minutes with nothing sent

	// Many correspondents: the one heard from longest ago gives way
	for (int i = 0; i < 20; i++) {
		char call[16], line[160];
		snprintf(call, sizeof call, "G%dABC", i);
		snprintf(line, sizeof line, "{\"t\":\"m\",\"fc\":\"%s\",\"tc\":\"T3EST\",\"m\":\"x\",\"ts\":%d}\r", call,
			 1796940000 + i);
		pkt_wchat_rx(&w, (const uint8_t *)line, strlen(line), now += 10);
	}
	no = pkt_wchat_order(&w, order);
	CHECK(no == PKT_WCHAT_CHATS && order[0] == gen);
	CHECK(strcmp(w.chat[order[1]].call, "G19ABC") == 0);	// the newest correspondent first

	// The link goes: the session ends, and what it learned is kept
	const char *late = "{\"t\":\"m\",\"fc\":\"M8ABC\",\"tc\":\"T3EST\",\"m\":\"late\",\"ts\":1796941000}\r";
	pkt_wchat_rx(&w, (const uint8_t *)late, strlen(late), now += 10);
	s0 = f.saves;
	pkt_wchat_poll(&w, false, now += 100);
	CHECK(!pkt_wchat_open_now(&w) && f.saves == s0 + 1 && f.saved.lm == 1796941000);

	// After a power-on the directory is empty (RAM only) while the kept lcts says the list is current: the login asks
	// for the whole list (lcts 0), or WPS would send no names
	static pkt_wchat_t w2;
	pkt_wchat_init(&w2, &ops, NULL);
	pkt_wps_base_t b2 = { 0 };
	b2.lcts = 1796930000000;
	b2.ch[0].cid = 1;
	b2.nch = 1;
	CHECK(pkt_wchat_open(&w2, "M0BPQ", "WPS", "T3EST-7", "Tester", &b2, now) && w2.wps.base.lcts == 0);
	// With the directory (this session's): the kept stamp goes as it was
	CHECK(w.ndir == 15 && pkt_wchat_open(&w, "M0BPQ", "WPS", "T3EST-7", "Tester", &b2, now) &&
	      w.wps.base.lcts == 1796930000000);

	printf("test_wpschat: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
