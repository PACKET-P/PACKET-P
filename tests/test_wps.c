// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The WhatsPac client's pieces (docs/WHATSPAC-PLAN.md phase 2): the JSON reader and writer (pkt_json), the compressor
// (pkt_deflate) against tinf's inflate, the framing both ways, and the session (pkt_wps) fed the frames a real WPS sent
// (tests/wps/fixtures, captured by tests/wps_capture.py).
#define _GNU_SOURCE	// memmem
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_deflate.h"
#include "pkt_json.h"
#include "pkt_wps.h"
#include "tinf.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static size_t load(const char *name, uint8_t *buf, size_t cap)
{
	char path[256];
	const char *dir = getenv("WPS_FIXTURES");
	snprintf(path, sizeof path, "%s/%s.bin", dir ? dir : "wps/fixtures", name);
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		printf("FAIL no fixture %s\n", path);
		fails++;
		return 0;
	}
	size_t n = fread(buf, 1, cap, f);
	fclose(f);
	return n;
}

// ---- pkt_json ----

static void test_json(void)
{
	const char *doc = " {\"t\":\"m\",\"n\":-42,\"f\":3.0,\"b\":true,\"z\":null,\"a\":[1,{\"x\":\"y\"},[]],"
			  "\"s\":\"Caf\\u00e9 \\u2615 \\ud83d\\ude00 \\\"q\\\" \\\\ \\/\"} ";
	pj_val_t r, v;
	CHECK(pj_doc(doc, strlen(doc), &r) && pj_type(r) == PJ_OBJ);
	CHECK(pj_get(r, "t", &v) && pj_streq(v, "m"));
	CHECK(pj_get_i64(r, "n", 0) == -42 && pj_get_i64(r, "f", 0) == 3 && pj_get_i64(r, "b", 0) == 1);
	CHECK(pj_get(r, "z", &v) && pj_type(v) == PJ_NULL);
	CHECK(pj_get_i64(r, "missing", 7) == 7);
	char s[64];
	CHECK(pj_get_str(r, "s", s, sizeof s) > 0 && strcmp(s, "Caf\xc3\xa9 \xe2\x98\x95 \xf0\x9f\x98\x80 \"q\" \\ /") == 0);
	// Cut at a character: 5 bytes of room hold "Caf" and not half of the e-acute
	CHECK(pj_get_str(r, "s", s, 5) == 3 && strcmp(s, "Caf") == 0);
	pj_iter_t it;
	pj_val_t x;
	int n = 0;
	CHECK(pj_get(r, "a", &v));
	pj_iter(v, &it);
	while (pj_next(&it, NULL, &x))
		n++;
	CHECK(n == 3);

	static const char *bad[] = { "{", "{\"a\":}", "[1,]", "{\"a\" 1}", "\"\x01\"", "{\"a\":tru}", "01x", "[1] 2",
				     "\"\\u12G4\"", "" };
	for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
		CHECK(!pj_doc(bad[i], strlen(bad[i]), &r));
	char deep[64];
	memset(deep, '[', 40);
	memset(deep + 40, ']', 20);
	CHECK(!pj_doc(deep, 60, &r));	// too deep (and unbalanced)

	// The writer: ASCII only, escapes, nesting, overflow
	char out[200];
	pjw_t w;
	pjw_init(&w, out, sizeof out);
	pjw_obj(&w);
	pjw_key(&w, "t"); pjw_str(&w, "m");
	pjw_key(&w, "m"); pjw_str(&w, "Caf\xc3\xa9 \xf0\x9f\x98\x80 \"x\"\n\x01 \xff!");
	pjw_key(&w, "n"); pjw_i64(&w, -1796939496123LL);
	pjw_key(&w, "a"); pjw_arr(&w); pjw_i64(&w, 1); pjw_obj(&w); pjw_end(&w); pjw_bool(&w, false); pjw_end(&w);
	pjw_end(&w);
	size_t len = pjw_done(&w);
	CHECK(len != 0 && strcmp(out, "{\"t\":\"m\",\"m\":\"Caf\\u00e9 \\ud83d\\ude00 \\\"x\\\"\\n\\u0001 \\ufffd!\","
				  "\"n\":-1796939496123,\"a\":[1,{},false]}") == 0);
	for (size_t i = 0; i < len; i++)
		CHECK((unsigned char)out[i] < 0x80);
	CHECK(pj_doc(out, len, &r) && pj_get_str(r, "m", s, sizeof s) > 0 && strncmp(s, "Caf\xc3\xa9 \xf0\x9f\x98\x80", 9) == 0);
	pjw_init(&w, out, 8);
	pjw_obj(&w); pjw_key(&w, "long key"); pjw_i64(&w, 1); pjw_end(&w);
	CHECK(pjw_done(&w) == 0);
}

// ---- pkt_deflate against tinf ----

static uint16_t work[PKT_DEFLATE_WORK];

static bool round_trip(const uint8_t *in, size_t n, size_t *zlen)
{
	static uint8_t z[8192], back[8192];
	size_t k = pkt_zlib_compress(in, n, z, sizeof z, work);
	if (zlen != NULL)
		*zlen = k;
	unsigned int bl = sizeof back;
	return k != 0 && tinf_zlib_uncompress(back, &bl, z, (unsigned int)k) == TINF_OK && bl == n && memcmp(back, in, n) == 0;
}

static void test_deflate(void)
{
	const char *c6 = "{\"t\":\"c\",\"n\":\"Matt\",\"c\":\"2E0SIP\",\"lm\":1765400000,\"le\":1765390000,\"led\":1765380000,"
		"\"lhts\":1765400000,\"lcts\":1755000000000,\"v\":\"0.1.0\",\"cc\":[{\"cid\":1,\"lp\":1740251305827,\"le\":"
		"1740252223588,\"led\":1738869165936},{\"cid\":2,\"lp\":1740251305828,\"le\":1740252223588,\"led\":1738869165936},"
		"{\"cid\":3,\"lp\":1740251305829,\"le\":1740252223588,\"led\":1738869165936},{\"cid\":5,\"lp\":1740251305831,\"le\":"
		"1740252223588,\"led\":1738869165936},{\"cid\":7,\"lp\":1740251305833,\"le\":1740252223588,\"led\":1738869165936},"
		"{\"cid\":9,\"lp\":1740251305835,\"le\":1740252223588,\"led\":1738869165936}]}";
	size_t zl = 0;
	CHECK(round_trip((const uint8_t *)c6, strlen(c6), &zl));
	printf("connect with 6 channels: %zu B JSON, %zu B zlib, %zu B framed\n", strlen(c6), zl, 8 + (zl + 2) / 3 * 4 + 2);
	CHECK(zl <= 180);		// Python's zlib with fixed codes: 177 B (246 B framed, the plan's figure)
	CHECK(round_trip((const uint8_t *)"", 0, NULL));
	CHECK(round_trip((const uint8_t *)"a", 1, NULL));
	static uint8_t big[PKT_DEFLATE_MAXIN + 1];
	uint32_t x = 1;
	for (size_t i = 0; i < sizeof big; i++) {	// noise, then runs, then text: literals, long matches, far matches
		x = x * 1103515245u + 12345u;
		big[i] = i < 300 ? (uint8_t)(x >> 16) : i < 650 ? (uint8_t)('A' + i / 100 % 3) : (uint8_t)("the quick brown fox "[i % 20]);
	}
	CHECK(round_trip(big, PKT_DEFLATE_MAXIN, NULL));
	uint8_t z1[2048];
	CHECK(pkt_zlib_compress(big, PKT_DEFLATE_MAXIN + 1, z1, sizeof z1, work) == 0);	// past the longest input
	uint8_t tiny[16];
	CHECK(pkt_zlib_compress((const uint8_t *)c6, strlen(c6), tiny, sizeof tiny, work) == 0);	// doesn't fit
}

// ---- framing ----

static void test_framing(void)
{
	static uint8_t out[2048], z[1024], line[2048];
	static char json[4096];
	const char *dm = "{\"t\":\"m\",\"fc\":\"2E0SIP\",\"tc\":\"M0ABC\",\"m\":\"Hi, testing from the DM-32\",\"ts\":1765400000}";
	size_t k = pkt_wps_frame(dm, strlen(dm), out, sizeof out, z, sizeof z, work, true);
	CHECK(k == strlen(dm) + 2 && memcmp(out, dm, strlen(dm)) == 0 && out[k - 2] == '\r' && out[k - 1] == '\n');

	char cc[700];
	pjw_t w;
	pjw_init(&w, cc, sizeof cc);
	pjw_obj(&w);
	pjw_key(&w, "t"); pjw_str(&w, "c");
	pjw_key(&w, "cc"); pjw_arr(&w);
	for (int i = 0; i < 6; i++) {
		pjw_obj(&w);
		pjw_key(&w, "cid"); pjw_i64(&w, i);
		pjw_key(&w, "lp"); pjw_i64(&w, 1740251305826LL + i);
		pjw_key(&w, "le"); pjw_i64(&w, 1740252223588LL);
		pjw_key(&w, "led"); pjw_i64(&w, 1738869165936LL);
		pjw_end(&w);
	}
	pjw_end(&w);
	pjw_end(&w);
	size_t cn = pjw_done(&w);
	k = pkt_wps_frame(cc, cn, out, sizeof out, z, sizeof z, work, false);
	CHECK(k == cn + 2 && out[0] == '{');	// plain by default
	k = pkt_wps_frame(cc, cn, out, sizeof out, z, sizeof z, work, true);
	CHECK(k != 0 && k < cn && memcmp(out, "\xc3\x83\xc2\x80", 4) == 0 && memcmp(out + k - 6, "\xc3\x83\xc2\x80\r\n", 6) == 0);
	// Back again, through each delimiter WPS or a node might hand us
	const char *got;
	size_t gn;
	memcpy(line, out, k - 2);
	CHECK(pkt_wps_unframe(line, k - 2, json, sizeof json, &got, &gn) && gn == cn && memcmp(got, cc, cn) == 0);
	size_t b64 = k - 10;
	for (int form = 0; form < 2; form++) {
		size_t d = form == 0 ? 2 : 1;
		const uint8_t *del = form == 0 ? (const uint8_t *)"\xc3\x80" : (const uint8_t *)"\xc0";
		memcpy(line, del, d);
		memcpy(line + d, out + 4, b64);
		memcpy(line + d + b64, del, d);
		CHECK(pkt_wps_unframe(line, b64 + 2 * d, json, sizeof json, &got, &gn) && gn == cn && memcmp(got, cc, cn) == 0);
	}
	memcpy(line, "\xc3\x80" "AAAA" "\xc3\x80", 8);
	CHECK(!pkt_wps_unframe(line, 8, json, sizeof json, &got, &gn));	// not zlib
	memcpy(line, out, k - 2);
	CHECK(!pkt_wps_unframe(line, k - 2, json, 100, &got, &gn));		// doesn't fit
}

// ---- the session against WPS's own frames ----

static struct {
	uint8_t sent[4096];
	size_t nsent;
	bool connected_called, link_ok;
	int ev[32];
	pkt_wps_ev_t last[32];
	char texts[16][PKT_WPS_TEXT];
	int ntexts;
	char ids[4][PKT_WPS_ID];
} f;

static bool f_connect(const char *target, void *ctx) { (void)target; (void)ctx; f.connected_called = true; return f.link_ok; }
static void f_disconnect(void *ctx) { (void)ctx; }
static bool f_send(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	if (f.nsent + n > sizeof f.sent)
		return false;
	memcpy(f.sent + f.nsent, d, n);
	f.nsent += n;
	return true;
}
static void f_event(const pkt_wps_ev_t *e, void *ctx)
{
	(void)ctx;
	f.ev[e->type]++;
	f.last[e->type] = *e;
	if ((e->type == PKT_WPS_EV_MESSAGE || e->type == PKT_WPS_EV_POST) && f.ntexts < 16)
		strcpy(f.texts[f.ntexts++], e->text);
}
static const pkt_wps_ops_t ops = { f_connect, f_disconnect, f_send, f_event };

static pkt_wps_t w;
static uint8_t fx[8192];

static void clear_events(void)
{
	memset(f.ev, 0, sizeof f.ev);
	f.ntexts = 0;
	f.nsent = 0;
}

static void feed(const char *name, uint32_t now)
{
	size_t n = load(name, fx, sizeof fx);
	for (size_t i = 0; i < n; i += 37)	// in pieces, as link frames come
		pkt_wps_rx(&w, fx + i, n - i < 37 ? n - i : 37, now);
}

// The sent bytes' one frame, unframed
static bool sent_frame(pj_val_t *r)
{
	static uint8_t line[4096];
	static char json[4096];
	const char *s;
	size_t n;
	if (f.nsent < 2 || f.sent[f.nsent - 2] != '\r')
		return false;
	memcpy(line, f.sent, f.nsent - 2);
	return pkt_wps_unframe(line, f.nsent - 2, json, sizeof json, &s, &n) && pj_doc(s, n, r);
}

static void test_session(void)
{
	pj_val_t r, v;
	uint32_t now = 1000;
	f.link_ok = true;
	pkt_wps_init(&w, &ops, NULL);
	w.learn_time = true;
	pkt_wps_base_t base = { 0 };
	base.ch[0].cid = 1;
	base.ch[1].cid = 2;
	base.nch = 2;

	// Through a node: its text, quiet, then "WPS"; a while later the connect object
	CHECK(pkt_wps_open(&w, "M0BPQ", "WPS", "t3est-7", "Tester", &base, now));
	CHECK(w.state == PKT_WPS_CONNECTING && strcmp(w.mycall, "T3EST") == 0);
	pkt_wps_poll(&w, true, now += 100);
	CHECK(w.state == PKT_WPS_NODE);
	pkt_wps_rx(&w, (const uint8_t *)"Welcome to the M0BPQ test node\r", 31, now += 100);
	pkt_wps_poll(&w, true, now += 1000);
	CHECK(w.state == PKT_WPS_NODE && f.nsent == 0);
	pkt_wps_poll(&w, true, now += 600);
	CHECK(w.state == PKT_WPS_APP && f.nsent == 4 && memcmp(f.sent, "WPS\r", 4) == 0);
	clear_events();
	pkt_wps_poll(&w, true, now += 3100);
	CHECK(w.state == PKT_WPS_HANDSHAKE);
	CHECK(sent_frame(&r) && pj_get(r, "t", &v) && pj_streq(v, "c") && pj_get_i64(r, "lm", -1) == 0);
	char s[64];
	CHECK(pj_get_str(r, "c", s, sizeof s) > 0 && strcmp(s, "T3EST") == 0);
	CHECK(pj_get(r, "cc", &v) && pj_type(v) == PJ_ARR);

	// The first connect: the channel list (compressed), who's online, the connect reply, names
	clear_events();
	feed("first_connect", now += 500);
	CHECK(f.ev[PKT_WPS_EV_CHANNEL] == 15 && f.ev[PKT_WPS_EV_CHANNELS_DONE] == 1 && w.base.lcts > 0);
	CHECK(strcmp(f.last[PKT_WPS_EV_CHANNEL].name, "") != 0);
	CHECK(f.ev[PKT_WPS_EV_ONLINE] == 1 && strcmp(f.last[PKT_WPS_EV_ONLINE].from, "T3EST") == 0);
	CHECK(f.ev[PKT_WPS_EV_CONNECTED] == 1 && f.last[PKT_WPS_EV_CONNECTED].flag);	// welcome: a new user
	CHECK(f.ev[PKT_WPS_EV_HAM] == 1 && w.base.lhts > 0);
	CHECK(w.state == PKT_WPS_SYNC && w.st.compressed == 1 && w.st.bad == 0);
	// ... and our own enquiry went out at the reply: its answer is WPS's time
	CHECK(sent_frame(&r) && pj_get(r, "t", &v) && pj_streq(v, "ue"));
	clear_events();
	feed("ue_self", now += 300);
	CHECK(f.ev[PKT_WPS_EV_USER] == 1 && f.ev[PKT_WPS_EV_TIME] == 1 && f.last[PKT_WPS_EV_TIME].ts > 1700000000);
	pkt_wps_poll(&w, true, now += 2000);
	CHECK(w.state == PKT_WPS_SYNC);
	pkt_wps_poll(&w, true, now += 1100);
	CHECK(w.state == PKT_WPS_LIVE && f.ev[PKT_WPS_EV_SYNCED] == 1);

	// Live: presence, messages with escapes and characters past ASCII, posts, receipts
	clear_events();
	feed("presence", now += 100);
	CHECK(f.ev[PKT_WPS_EV_USER_ON] == 1 && strcmp(f.last[PKT_WPS_EV_USER_ON].from, "M8ABC") == 0);
	clear_events();
	feed("live", now += 100);
	CHECK(f.ev[PKT_WPS_EV_MESSAGE] == 3 && f.ev[PKT_WPS_EV_POST] == 3);
	CHECK(strcmp(f.texts[1], "Caf\xc3\xa9 at 7? \xe2\x98\x95 73") == 0);
	CHECK(strcmp(f.texts[2], "Line with \"quotes\" and a \\ backslash") == 0);
	CHECK(f.last[PKT_WPS_EV_POST].cid == 1 && strcmp(f.last[PKT_WPS_EV_POST].from, "M8ABC") == 0);
	CHECK(w.base.lm > 0 && w.base.ch[0].lp > 0);
	clear_events();
	feed("receipts", now += 100);
	CHECK(f.ev[PKT_WPS_EV_MSG_ACK] == 1 && strstr(f.last[PKT_WPS_EV_MSG_ACK].id, "-T3EST") != NULL);
	CHECK(f.ev[PKT_WPS_EV_POST_ACK] == 1 && f.last[PKT_WPS_EV_POST_ACK].ts2 > 0);
	clear_events();
	feed("keepalive", now += 100);
	CHECK(w.st.bad == 0 && f.ntexts == 0);

	// Sending: a short message plain, ASCII only
	clear_events();
	CHECK(pkt_wps_message(&w, "M8ABC", "Caf\xc3\xa9 from the radio", 1796939500, NULL));
	CHECK(f.nsent > 0 && f.sent[0] == '{' && memmem(f.sent, f.nsent, "Caf\\u00e9", 9) != NULL);
	for (size_t i = 0; i < f.nsent; i++)
		CHECK(f.sent[i] < 0x80);
	clear_events();
	CHECK(pkt_wps_post(&w, 1, "Post", 1796939500000LL, 0, NULL));
	CHECK(sent_frame(&r) && pj_get_i64(r, "cid", 0) == 1 && pj_get_i64(r, "ts", 0) == 1796939500000LL);
	clear_events();
	CHECK(pkt_wps_unpause(&w, 1, 10) && sent_frame(&r) && pj_get(r, "t", &v) && pj_streq(v, "cu"));

	// The reconnect's catch-up: a paused channel, messages in batches, names
	clear_events();
	feed("reconnect", now += 100);
	CHECK(f.ev[PKT_WPS_EV_CONNECTED] == 1 && f.last[PKT_WPS_EV_CONNECTED].n1 == 7 && f.last[PKT_WPS_EV_CONNECTED].n2 == 13);
	CHECK(f.ev[PKT_WPS_EV_PAUSED] == 1 && f.last[PKT_WPS_EV_PAUSED].cid == 1 && f.last[PKT_WPS_EV_PAUSED].n1 == 13);
	CHECK(f.ev[PKT_WPS_EV_MESSAGE] == 7 && f.last[PKT_WPS_EV_MESSAGE].flag);
	CHECK(f.ev[PKT_WPS_EV_ONLINE] == 2 && f.ev[PKT_WPS_EV_HAM] == 2);
	clear_events();
	feed("unpause", now += 100);
	CHECK(f.ev[PKT_WPS_EV_POST] == 10 && f.last[PKT_WPS_EV_POST].cid == 1);
	clear_events();
	feed("subscribe", now += 100);
	CHECK(f.ev[PKT_WPS_EV_SUBSCRIBED] == 1 && f.last[PKT_WPS_EV_SUBSCRIBED].cid == 3 && w.base.nch == 3);
	clear_events();
	feed("new_browser", now += 100);
	CHECK(f.ev[PKT_WPS_EV_MESSAGE] == 10 && w.st.bad == 0);

	// A line too long to hold is dropped whole; the next one is read
	static uint8_t longline[PKT_WPS_LINE + 500];
	memset(longline, 'x', sizeof longline);
	longline[0] = '{';
	clear_events();
	pkt_wps_rx(&w, longline, sizeof longline, now);
	pkt_wps_rx(&w, (const uint8_t *)"\r{\"t\":\"uc\",\"c\":\"G4XYZ\"}\r", 24, now);
	CHECK(w.st.oversize == 1 && f.ev[PKT_WPS_EV_USER_ON] == 1);
	// Malformed JSON and node text count, and change nothing
	uint32_t bad = w.st.bad;
	pkt_wps_rx(&w, (const uint8_t *)"{\"t\":\"m\",\"fc\":}\r*** Disconnected from Stream 1\r", 47, now);
	CHECK(w.st.bad == bad + 1);

	// The link going down ends it
	pkt_wps_poll(&w, false, now += 100);
	CHECK(w.state == PKT_WPS_FAILED);
	printf("frames %u (compressed %u), bad %u, oversize %u, largest JSON %u B, largest line %u B\n", w.st.frames,
	       w.st.compressed, w.st.bad, w.st.oversize, w.st.json_max, w.st.line_max);

	// WPS's own callsign: no command, the connect object after a moment
	clear_events();
	CHECK(pkt_wps_open(&w, "WTSPAC", "", "T3EST", "Tester", NULL, now));
	pkt_wps_poll(&w, true, now += 100);
	CHECK(w.state == PKT_WPS_APP && f.nsent == 0);
	pkt_wps_poll(&w, true, now += 1100);
	CHECK(w.state == PKT_WPS_HANDSHAKE && f.nsent > 0);
	f.link_ok = false;
	pkt_wps_close(&w, now);
	pkt_wps_poll(&w, false, now += 100);
	CHECK(w.state == PKT_WPS_IDLE);
	CHECK(!pkt_wps_open(&w, "M0BPQ", "WPS", "T3EST", "", NULL, now) && w.state == PKT_WPS_FAILED);
}

// Lent receive buffers (how CONFIG_PKT_WPS_SCRATCH builds run, the RT3S): a line longer than the lent line buffer is
// dropped whole; taking them back ends an open session at once, nothing reads into them after, and no session opens
static void test_lent_buffers(void)
{
	static uint8_t line[256];
	static char json[512];
	uint32_t now = 1000;
	f.link_ok = true;
	pkt_wps_init(&w, &ops, NULL);
	pkt_wps_buffers(&w, line, sizeof line, json, sizeof json);
	CHECK(w.line == line && w.line_cap == sizeof line && w.json == json && w.json_cap == sizeof json);
	CHECK(pkt_wps_open(&w, "WTSPAC", "", "T3EST", "Tester", NULL, now));
	pkt_wps_poll(&w, true, now += 100);
	static uint8_t big[300];
	memset(big, 'x', sizeof big);
	big[0] = '{';
	uint32_t over = w.st.oversize;
	pkt_wps_rx(&w, big, sizeof big, now);
	pkt_wps_rx(&w, (const uint8_t *)"\r", 1, now);
	CHECK(w.st.oversize == over + 1 && w.len == 0);
	pkt_wps_rx(&w, (const uint8_t *)"{\"t\"", 5, now);	// part of a line in hand
	CHECK(w.len == 5);
	pkt_wps_buffers(&w, NULL, 0, NULL, 0);
	CHECK(w.state == PKT_WPS_FAILED && w.line == NULL && w.json == NULL && w.len == 0);
	memset(line, 0, sizeof line);
	pkt_wps_rx(&w, (const uint8_t *)"{\"t\":\"k\"}\r", 10, now);	// nothing lands in them
	for (size_t i = 0; i < sizeof line; i++)
		CHECK(line[i] == 0);
	CHECK(!pkt_wps_open(&w, "WTSPAC", "", "T3EST", "Tester", NULL, now) && w.state == PKT_WPS_FAILED);
}

// Through two nodes: the first's text, quiet, "C SIPBPQ"; nothing until it says connected (its next node's text then
// counts); quiet again, "WPS". A node that can't connect onward ends the session with its words
static void test_hop(void)
{
	uint32_t now = 1000;
	f.link_ok = true;
	pkt_wps_init(&w, &ops, NULL);
	CHECK(pkt_wps_open(&w, "M9RLD-10", "C SIPBPQ;WPS", "T3EST", "Tester", NULL, now));
	pkt_wps_poll(&w, true, now += 100);
	CHECK(w.state == PKT_WPS_NODE);
	clear_events();
	pkt_wps_rx(&w, (const uint8_t *)"M9RLD-10} Welcome\r", 18, now += 100);
	pkt_wps_poll(&w, true, now += 1600);
	CHECK(w.state == PKT_WPS_NODE && w.hop_wait && f.nsent == 9 && memcmp(f.sent, "C SIPBPQ\r", 9) == 0);
	pkt_wps_poll(&w, true, now += 30000);		// a slow connect: no quiet counts while waiting
	CHECK(w.state == PKT_WPS_NODE && f.nsent == 9);
	pkt_wps_rx(&w, (const uint8_t *)"M9RLD-10} Connected to SIPBPQ:2E0SIP-7\r", 39, now += 100);
	CHECK(w.state == PKT_WPS_NODE && !w.hop_wait);
	pkt_wps_rx(&w, (const uint8_t *)"Welcome to SIPBPQ\r", 18, now += 300);
	pkt_wps_poll(&w, true, now += 1000);
	CHECK(f.nsent == 9);
	pkt_wps_poll(&w, true, now += 600);
	CHECK(w.state == PKT_WPS_APP && f.nsent == 13 && memcmp(f.sent + 9, "WPS\r", 4) == 0);
	pkt_wps_close(&w, now);
	pkt_wps_poll(&w, false, now += 100);
	CHECK(w.state == PKT_WPS_IDLE);

	// The onward connect fails: the node's words as the status
	clear_events();
	CHECK(pkt_wps_open(&w, "M9RLD-10", "C SIPBPQ;WPS", "T3EST", "Tester", NULL, now));
	pkt_wps_poll(&w, true, now += 100);
	pkt_wps_poll(&w, true, now += 1600);
	CHECK(w.hop_wait);
	pkt_wps_rx(&w, (const uint8_t *)"M9RLD-10} Failure with SIPBPQ\r", 30, now += 5000);
	CHECK(w.state == PKT_WPS_FAILED && strstr(w.status, "Failure with SIPBPQ") != NULL);

	// The pico-node: its own words each way, and a command it doesn't know
	static const struct { const char *said; bool ok; } said[] = {
		{ "*** Connected to SIPBPQ\r", true },
		{ "*** Failure with SIPBPQ: no answer or busy\r", false },
		{ "*** Busy or refused\r", false },
		{ "*** No answer\r", false },
		{ "*** Link failure\r", false },
		{ "M9RLD-10> Unknown command: SIPBPQ  (type H for help)\r", false },
		{ "*** DISCONNECTED from SIPBPQ\r", false },
	};
	for (size_t k = 0; k < sizeof said / sizeof said[0]; k++) {
		CHECK(pkt_wps_open(&w, "M9RLD-10", "C SIPBPQ;WPS", "T3EST", "Tester", NULL, now));
		pkt_wps_poll(&w, true, now += 100);
		pkt_wps_poll(&w, true, now += 1600);
		pkt_wps_rx(&w, (const uint8_t *)said[k].said, strlen(said[k].said), now += 2000);
		CHECK(said[k].ok ? w.state == PKT_WPS_NODE && !w.hop_wait : w.state == PKT_WPS_FAILED);
		if (said[k].ok) {
			pkt_wps_close(&w, now);
			pkt_wps_poll(&w, false, now += 100);
		}
	}

	// ... or says nothing at all
	clear_events();
	CHECK(pkt_wps_open(&w, "M9RLD-10", "C SIPBPQ;WPS", "T3EST", "Tester", NULL, now));
	pkt_wps_poll(&w, true, now += 100);
	pkt_wps_poll(&w, true, now += 1600);
	pkt_wps_poll(&w, true, now += 60000);
	CHECK(w.state == PKT_WPS_FAILED && f.nsent == 9);
}

int main(void)
{
	test_json();
	test_deflate();
	test_framing();
	test_session();
	test_hop();
	test_lent_buffers();
	printf("test_wps: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
