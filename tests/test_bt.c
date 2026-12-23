// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS and the terminal over Bluetooth (src/pkt/pkt_bt.c) on a fake module: start-up (+READY, the version probe, no
// module), the link (+CONN, +DISC, a set of peers, +READY, a write without a connection line), a central's writes as
// binary payloads split across reads, the TNC's frames KISS encoded in AT+DATA sends paced by OK, refusals and the SPP
// guess, time-outs, junk and long lines, SPP (+ADATA in, AT+ADATA out), the setting on Terminal (the first byte
// decides, text out, KISS ON and Ctrl-C back, the peer going), the setting moved and off, the line log.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_bt.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static struct {
	int starts, supply;		// start calls; the supply (-1 never set)
	uint8_t in[4096];		// what the module sends, read in chunks of chunk bytes
	size_t in_n, in_at, chunk;
	uint8_t out[8192];		// what we send the module
	size_t out_n;
	uint8_t kiss[4096];		// the central's bytes passed to the KISS decoder
	size_t kiss_n;
	int kiss_ends, live;
	uint8_t frames[8][512];		// the TNC's frames for the host
	size_t frame_n[8];
	int nframes, frame_at;
	uint8_t typed[1024];		// the terminal's input
	size_t typed_n;
	char text[2048];		// the terminal's text waiting to go
	size_t text_n;
	int term_ends, term_writes;	// pkt_bt_term_in calls
	bool kiss_req;			// KISS ON typed
} f;

static void io_start(void) { f.starts++; }
static void io_supply(bool on) { f.supply = on; }
static size_t io_read(uint8_t *buf, size_t max)
{
	size_t n = f.in_n - f.in_at;
	if (n > max)
		n = max;
	if (n > f.chunk)
		n = f.chunk;
	memcpy(buf, f.in + f.in_at, n);
	f.in_at += n;
	return n;
}
static size_t io_write(const uint8_t *buf, size_t len)
{
	memcpy(f.out + f.out_n, buf, len);
	f.out_n += len;
	return len;
}
static uint32_t baud;
static void io_baud(uint32_t r) { baud = r; }
static const pkt_bt_io_t io = { io_start, io_supply, io_read, io_write, io_baud };

size_t pkt_bt_kiss_in(const uint8_t *buf, size_t n, uint32_t now_ms)
{
	(void)now_ms;
	memcpy(f.kiss + f.kiss_n, buf, n);
	f.kiss_n += n;
	size_t frames = 0;
	for (size_t i = 0; i < n; i++)
		frames += buf[i] == 0xC0u && f.kiss_n > 1;	// a closing FEND, roughly
	return frames;
}
void pkt_bt_kiss_end(void) { f.kiss_ends++; }
void pkt_bt_live(bool on) { f.live = on; }
size_t pkt_bt_frame_take(uint8_t *out, size_t max)
{
	if (f.frame_at >= f.nframes)
		return 0;
	size_t n = f.frame_n[f.frame_at];
	if (n > max)
		return 0;
	memcpy(out, f.frames[f.frame_at++], n);
	return n;
}

void pkt_bt_term_in(const uint8_t *buf, size_t n, uint32_t now_ms)
{
	(void)now_ms;
	f.term_writes++;
	memcpy(f.typed + f.typed_n, buf, n);
	f.typed_n += n;
}
size_t pkt_bt_term_take(uint8_t *out, size_t max)
{
	size_t n = f.text_n < max ? f.text_n : max;
	memcpy(out, f.text, n);
	memmove(f.text, f.text + n, f.text_n - n);
	f.text_n -= n;
	return n;
}
void pkt_bt_term_end(void) { f.term_ends++; }
bool pkt_bt_term_kiss(void)
{
	bool k = f.kiss_req;
	f.kiss_req = false;
	return k;
}

static void reset(void)
{
	memset(&f, 0, sizeof f);
	f.supply = -1;
	f.chunk = 64;
}

static void module(const void *s, size_t n)
{
	memcpy(f.in + f.in_n, s, n);
	f.in_n += n;
}
#define SAY(s) module(s, sizeof(s) - 1u)

static void frame(const uint8_t *p, size_t n)
{
	memcpy(f.frames[f.nframes], p, n);
	f.frame_n[f.nframes++] = n;
}

// What we sent since the last call matches s exactly
static bool sent(const void *s, size_t n)
{
	bool ok = f.out_n == n && memcmp(f.out, s, n) == 0;
	if (!ok) {
		printf("  sent %zu bytes: ", f.out_n);
		for (size_t i = 0; i < f.out_n; i++)
			printf(f.out[i] >= 32 && f.out[i] < 127 ? "%c" : "\\x%02x", f.out[i]);
		printf("\n");
	}
	f.out_n = 0;
	return ok;
}
#define SENT(s) sent(s, sizeof(s) - 1u)

// A module that is on and connected, at t ms
static void up(pkt_bt_t *b, uint32_t *t)
{
	pkt_bt_init(b, &io);
	pkt_bt_poll(b, true, *t);
	SAY("\0\r\n+READY\r\n");
	pkt_bt_poll(b, true, *t += 300);
	SAY("\r\n+VER:ET25_BFDZ_V1004\r\n\r\n+CONN:0A0B0C0D0E0F\r\n");
	pkt_bt_poll(b, true, *t += 20);
	f.out_n = 0;
}

static void test_start(void)
{
	pkt_bt_t b;
	reset();
	pkt_bt_init(&b, &io);
	pkt_bt_poll(&b, false, 0);
	CHECK(f.starts == 0 && f.supply == -1 && b.state == PKT_BT_OFF);	// off: nothing touched
	pkt_bt_poll(&b, true, 10);
	CHECK(f.starts == 1 && f.supply == 1 && b.state == PKT_BT_BOOT);
	pkt_bt_poll(&b, true, 500);
	CHECK(b.state == PKT_BT_BOOT && f.out_n == 0);	// waits quietly for the module
	SAY("\0\r\n+READY\r\n");			// its NUL at power-on is junk
	pkt_bt_poll(&b, true, 600);
	CHECK(b.state == PKT_BT_ON && b.readies == 1 && b.junk == 1);
	CHECK(SENT("AT+VER?\r\n"));			// for the version
	SAY("\r\n+VER:ET25_BFDZ_V1004\r\n");
	pkt_bt_poll(&b, true, 620);
	CHECK(strcmp(b.ver, "ET25_BFDZ_V1004") == 0);
	CHECK(SENT("AT+SCAN=1\r\n"));			// then a classic scan: SPP takes connections after it
	SAY("\r\n+VER:ET25_BFDZ_V1004\r\n");
	pkt_bt_poll(&b, true, 640);
	CHECK(f.out_n == 0);				// once a power-up
	CHECK(!pkt_bt_taken(&b));			// on, but nobody connected
}

static void test_probe(void)
{
	pkt_bt_t b;
	reset();
	pkt_bt_init(&b, &io);
	pkt_bt_poll(&b, true, 0);
	pkt_bt_poll(&b, true, PKT_BT_BOOT_MS);		// no +READY: the probe, at once
	CHECK(b.state == PKT_BT_PROBE && SENT("AT+VER?\r\n"));
	pkt_bt_poll(&b, true, PKT_BT_BOOT_MS + 100);
	CHECK(f.out_n == 0);				// not before PKT_BT_PROBE_MS
	SAY("OK\r\n");					// any line is a module
	pkt_bt_poll(&b, true, PKT_BT_BOOT_MS + 200);
	CHECK(b.state == PKT_BT_ON);

	// No module at all: five probes, then absent with the supply off
	reset();
	pkt_bt_init(&b, &io);
	uint32_t t = 0;
	pkt_bt_poll(&b, true, t);
	for (t = PKT_BT_BOOT_MS; t < PKT_BT_BOOT_MS + 3000u; t += 50)
		pkt_bt_poll(&b, true, t);
	CHECK(b.state == PKT_BT_ABSENT && f.supply == 0);
	CHECK(f.out_n == PKT_BT_PROBES * 9u);
	f.out_n = 0;
	pkt_bt_poll(&b, true, t + 10000);
	CHECK(b.state == PKT_BT_ABSENT && f.out_n == 0);	// for good, until the setting goes off and on
	pkt_bt_poll(&b, false, t + 10001);
	pkt_bt_poll(&b, true, t + 10002);
	CHECK(b.state == PKT_BT_BOOT && f.supply == 1 && f.starts == 1);	// the UART is set up once per instance
}

static void test_link(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	CHECK(b.connected && pkt_bt_taken(&b) && f.live == 1 && b.conns == 1 && f.kiss_ends == 1);
	SAY("\r\n+CONN:0A0B0C0D0E0F\r\n");		// again: still one link
	pkt_bt_poll(&b, true, t += 10);
	CHECK(b.conns == 1);
	SAY("\r\n+DISC:0A0B0C0D0E0F\r\n");
	pkt_bt_poll(&b, true, t += 10);
	CHECK(!b.connected && !pkt_bt_taken(&b) && f.live == 0 && f.kiss_ends == 2);
	SAY("+CONN=0A0B0C0D0E0F\r\n");			// '=' as well as ':'
	pkt_bt_poll(&b, true, t += 10);
	CHECK(b.connected && b.conns == 2 && b.npeers == 1);
	SAY("+CONN:000000000000\r\n");			// an SPP peer (classic gives zeros): two peers, one link
	pkt_bt_poll(&b, true, t += 10);
	CHECK(b.connected && b.conns == 2 && b.npeers == 2);
	SAY("+DISC:665544332211\r\n");			// an address never connected, with two: ignored
	pkt_bt_poll(&b, true, t += 10);
	CHECK(b.connected && b.npeers == 2);
	SAY("+DISC:0A0B0C0D0E0F\r\n");			// one goes: the other keeps the link
	pkt_bt_poll(&b, true, t += 10);
	CHECK(b.connected && b.npeers == 1 && f.live == 1);
	SAY("+DISC:000000000000\r\n");			// the last
	pkt_bt_poll(&b, true, t += 10);
	CHECK(!b.connected && b.npeers == 0 && f.live == 0);
	SAY("+CONN:112233445566\r\n+DISC:665544332211\r\n");	// the one peer named otherwise going: gone
	pkt_bt_poll(&b, true, t += 10);
	CHECK(!b.connected && b.conns == 3);
	SAY("+DATA:00,2\r\nhi");			// a write without a connection line is a link
	pkt_bt_poll(&b, true, t += 10);
	CHECK(b.connected && f.kiss_n == 2 && memcmp(f.kiss, "hi", 2) == 0);
	SAY("\r\n+READY\r\n");				// the module restarted: no link
	pkt_bt_poll(&b, true, t += 10);
	CHECK(!b.connected && f.live == 0 && b.readies == 2);
}

static void test_payload(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	// A binary payload holding what would be lines, and the line after it, read 3 bytes at a time
	static const uint8_t p[] = { 0xC0, 0x00, '\n', '+', 'O', 'K', '\r', '\n', 'E', 0xDB, 0xDC, 0x00, 0xC0 };
	SAY("\r\n+DATA:00,13\r\n");
	module(p, sizeof p);
	SAY("\r\nOK\r\n+DATA:01,1\r\nZ");
	f.chunk = 3;
	for (int i = 0; i < 20; i++)
		pkt_bt_poll(&b, true, t += 5);
	CHECK(f.kiss_n == 14 && memcmp(f.kiss, p, 13) == 0 && f.kiss[13] == 'Z');
	CHECK(b.bytes_in == 14 && b.frames_in >= 1);
	CHECK(b.chan[0] == '0' && b.chan[1] == '1');	// the channel of the last write: replies go there
	// Bad lengths are junk and take no bytes
	unsigned junk = b.junk;
	SAY("+DATA:00,0\r\n+DATA:00,1000\r\n+DATA:00\r\n");
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.junk == junk + 3 && b.payload == 0);
	// A line past PKT_BT_LINE_MAX is junk; the next one still counts
	char longline[400];
	memset(longline, 'A', sizeof longline);
	longline[0] = '+';
	module(longline, sizeof longline);
	SAY("\r\n+DISC:1\r\n");
	f.chunk = 64;
	for (int i = 0; i < 10; i++)
		pkt_bt_poll(&b, true, t += 5);
	CHECK(b.junk == junk + 4 && !b.connected);
}

static void test_out(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	static const uint8_t f1[] = { 0x00, 0xC0, 'A', 0xDB };
	static const uint8_t f2[] = { 0x00, 'B' };
	frame(f1, sizeof f1);
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(SENT("AT+DATA=00,008\r\n\xC0\x00\xDB\xDC" "A\xDB\xDD\xC0"));	// escaped, one frame per send
	CHECK(b.send_wait && b.frames_out == 1);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(f.out_n == 0);				// the second waits for OK
	SAY("\r\nOK\r\n");
	pkt_bt_poll(&b, true, t += 5);
	CHECK(SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	// No OK: the next goes after PKT_BT_SEND_MS, counted
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += PKT_BT_SEND_MS - 10);
	CHECK(f.out_n == 0);
	pkt_bt_poll(&b, true, t += 20);
	CHECK(b.timeouts == 1 && SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	// Refused (ERR) ends the wait too; before the peer wrote anything, the next send tries SPP
	frame(f2, sizeof f2);
	SAY("ERR:1\r\n");
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.refused == 1 && SENT("AT+ADATA=01,004\r\n\xC0\x00" "B\xC0"));
	frame(f2, sizeof f2);
	SAY("+ERR:1\r\n");				// and back
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.refused == 2 && SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	frame(f2, sizeof f2);
	SAY("OK\r\n+DATA:00,1\r\n\xC0" "ERR:1\r\n");	// once it wrote, its transport is known: no guessing
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.via == PKT_BT_VIA_BLE && SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	SAY("ERR:1\r\n");
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.refused == 3 && SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	// Disconnected: frames stay with the TNC (the serial port takes them)
	SAY("OK\r\n+DISC:0A0B0C0D0E0F\r\n");
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(f.out_n == 0 && f.frame_at == f.nframes - 1);
	// The longest frame the TNC hands out: 400 bytes, every one escaped, still one send
	reset();
	up(&b, &t);
	uint8_t big[400];
	memset(big, 0xC0, sizeof big);
	big[0] = 0x00;
	frame(big, sizeof big);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(f.out_n == 16u + 801u && memcmp(f.out, "AT+DATA=00,801\r\n", 16) == 0);
	f.out_n = 0;
}

static void test_again(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	static const uint8_t f2[] = { 0x00, 'B' };
	frame(f2, sizeof f2);
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	SAY("+ERR:4\r\n");				// not ready: the same bytes again after PKT_BT_RETRY_MS, before the next
	pkt_bt_poll(&b, true, t += 5);
	CHECK(f.out_n == 0 && b.refused == 1);
	pkt_bt_poll(&b, true, t += PKT_BT_RETRY_MS);
	CHECK(SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0") && b.retries == 1 && f.frame_at == 1);
	for (unsigned i = 0; i < PKT_BT_TRIES; i++) {	// refused every time: given up after PKT_BT_TRIES
		SAY("ERR:4\r\n");
		pkt_bt_poll(&b, true, t += 5);
		pkt_bt_poll(&b, true, t += PKT_BT_RETRY_MS);
	}
	CHECK(b.retries == PKT_BT_TRIES && f.frame_at == 2);	// then the next frame
	CHECK(SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0" "AT+DATA=00,004\r\n\xC0\x00" "B\xC0"
		   "AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	SAY("ERR:1\r\n");				// nothing connected: not again
	pkt_bt_poll(&b, true, t += PKT_BT_RETRY_MS + 5);
	CHECK(b.retries == PKT_BT_TRIES && f.out_n == 0);
}

static void test_spp(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	SAY("+DISC:0A0B0C0D0E0F,HOSTDEVICE\r\n");		// up's central (its line untagged): gone
	SAY("+CONN:000000000000,SPP\r\n");			// an SPP peer that only listens: replies go by SPP
	pkt_bt_poll(&b, true, t += 5);
	static const uint8_t f1[] = { 0x00, 'A' };
	frame(f1, sizeof f1);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.connected && b.via == PKT_BT_VIA_NONE && SENT("AT+ADATA=01,004\r\n\xC0\x00" "A\xC0"));
	SAY("OK\r\n+ADATA:00,3\r\n\xC0\x00\xC0");		// it writes
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.via == PKT_BT_VIA_SPP && b.spp_in == 1 && f.kiss_n == 3 && b.bytes_in == 3);
	static const uint8_t f2[] = { 0x00, 'B' };
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(SENT("AT+ADATA=01,004\r\n\xC0\x00" "B\xC0"));	// replies go back over SPP
	SAY("OK\r\n+CONN:112233445566,HOSTDEVICE\r\n+DATA:00,1\r\n\xC0");	// a BLE central too, writing
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.via == PKT_BT_VIA_BLE && b.npeers == 2 && SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	SAY("OK\r\n+DISC:000000000000,SPP\r\n");		// the SPP peer goes: the central keeps the link
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.connected && b.npeers == 1);
}

// The setting on Terminal: a module that is on and a peer connected
static void up_term(pkt_bt_t *b, uint32_t *t)
{
	pkt_bt_init(b, &io);
	pkt_bt_poll(b, PKT_BT_WANT_TERM, *t);
	SAY("\r\n+READY\r\n");
	pkt_bt_poll(b, PKT_BT_WANT_TERM, *t += 300);
	SAY("+CONN:112233445566\r\n");
	pkt_bt_poll(b, PKT_BT_WANT_TERM, *t += 20);
	f.out_n = 0;
}

static void test_term(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up_term(&b, &t);
	static const uint8_t f2[] = { 0x00, 'B' };
	frame(f2, sizeof f2);
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.connected && b.sess == PKT_BT_SESS_NONE && f.live == 0 && !pkt_bt_taken(&b));	// waits for the peer
	CHECK(f.out_n == 0 && f.frame_at == 0);		// the TNC's frames stay for the serial port
	SAY("+DATA:00,6\r\nhelp\r\n");			// text: the terminal
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_TERM && b.terms == 1 && f.typed_n == 6 && memcmp(f.typed, "help\r\n", 6) == 0);
	f.typed_n = 0;
	f.chunk = 3;					// a write read 3 bytes at a time reaches the terminal whole
	SAY("+DATA:00,9\r\ndisplay\r\n");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 1);
	CHECK(f.typed_n == 9 && f.term_writes == 2 && memcmp(f.typed, "display\r\n", 9) == 0);
	f.chunk = 64;
	CHECK(f.live == 0 && f.kiss_n == 0);
	// Its text: in sends of up to PKT_BT_TEXT_MAX, paced by OK
	memset(f.text, 'x', 300);
	f.text_n = 300;
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(f.out_n == 16u + PKT_BT_TEXT_MAX && memcmp(f.out, "AT+DATA=00,240\r\n", 16) == 0);
	f.out_n = 0;
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(f.out_n == 0);
	SAY("OK\r\n");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(f.out_n == 16u + 60u && memcmp(f.out, "AT+DATA=00,060\r\n", 16) == 0 && b.text_out == 300);
	f.out_n = 0;
	SAY("OK\r\n");
	// KISS ON typed: the session is KISS, live, the TNC's frames come
	f.kiss_req = true;
	SAY("+DATA:00,9\r\nKISS ON\r\n");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_KISS && b.from_term && f.live == 1 && pkt_bt_taken(&b));
	CHECK(SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
	SAY("OK\r\n+DATA:00,3\r\n\xC0\x03\xC0");		// a 03 inside a KISS write is KISS's (SLOTTIME)
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_KISS && f.kiss_n == 3);
	size_t typed = f.typed_n;
	SAY("+DATA:00,1\r\n\x03");				// Ctrl-C at a write's start: back to the terminal
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_TERM && f.live == 0 && f.typed_n == typed + 1 && f.typed[typed] == 0x03);
	CHECK(b.terms == 2);
	// The peer goes: the terminal ends
	SAY("+DISC:112233445566\r\n");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(!b.connected && b.sess == PKT_BT_SESS_NONE && f.term_ends == 1);

	// A KISS app on the setting Terminal: its first byte a FEND
	reset();
	up_term(&b, &t);
	SAY("+DATA:00,4\r\n\xC0\x00" "A\xC0");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_KISS && !b.from_term && f.live == 1 && f.kiss_n == 4 && f.typed_n == 0);
	SAY("+DATA:00,1\r\n\x03");				// no Ctrl-C way out of a KISS app's session
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_KISS && f.kiss_n == 5);
	SAY("+DISC:112233445566\r\n");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(f.live == 0 && f.term_ends == 0);
}

static void test_moved(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up_term(&b, &t);
	SAY("+DATA:00,1\r\n\r");
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);
	CHECK(b.sess == PKT_BT_SESS_TERM);
	pkt_bt_poll(&b, PKT_BT_WANT_KISS, t += 5);		// to KISS: the terminal ends, KISS at once
	CHECK(b.sess == PKT_BT_SESS_KISS && f.term_ends == 1 && f.live == 1);
	pkt_bt_poll(&b, PKT_BT_WANT_TERM, t += 5);		// to Terminal: KISS ends, the next byte decides
	CHECK(b.sess == PKT_BT_SESS_NONE && f.live == 0 && b.connected);
	pkt_bt_poll(&b, PKT_BT_WANT_OFF, t += 5);
	CHECK(!b.connected && f.supply == 0 && b.state == PKT_BT_OFF);
}

static void test_log(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	SAY("+A\r\n+B\r\n+C\r\n+CONN:0123456789012345678901234567890123456789XYZ\r\n");
	pkt_bt_poll(&b, true, t += 5);
	// The last PKT_BT_LOG lines, oldest at log_at, each cut to PKT_BT_LOG_LEN - 1
	CHECK(strcmp(b.log[b.log_at], "+A") == 0);
	CHECK(strcmp(b.log[(b.log_at + 2u) % PKT_BT_LOG], "+C") == 0);
	const char *last = b.log[(b.log_at + 3u) % PKT_BT_LOG];
	CHECK(strlen(last) == PKT_BT_LOG_LEN - 1u && strncmp(last, "+CONN:0123", 10) == 0);
}

static void test_off(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	reset();
	up(&b, &t);
	pkt_bt_poll(&b, false, t += 5);
	CHECK(b.state == PKT_BT_OFF && f.supply == 0 && !b.connected && f.live == 0);
	SAY("+CONN:0A0B0C0D0E0F\r\n");
	pkt_bt_poll(&b, false, t += 5);
	CHECK(!b.connected);				// off: its lines aren't read
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.state == PKT_BT_BOOT && f.supply == 1);
}

static void test_tunnel(void)
{
	pkt_bt_t b;
	uint32_t t = 0;
	uint8_t o[64];
	reset();
	pkt_bt_init(&b, &io);
	CHECK(!pkt_bt_tunnel_start(&b, t));		// Bluetooth off
	up(&b, &t);
	SAY("+CONN:0A0B0C0D0E0F\r\n");
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.connected && pkt_bt_tunnel_start(&b, t) && !b.connected);
	f.out_n = 0;
	baud = 0;
	static const uint8_t in[] = { 1, 2, 0x10, 0x10, 3, 0x10, 'B', 0x80, 0x25, 0, 0, 4, 0x10 };
	pkt_bt_tunnel_in(&b, in, sizeof(in), t);	// cut after an escape
	CHECK(baud == 9600u && f.out_n == 5u && memcmp(f.out, "\1\2\x10\3\4", 5) == 0);
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10", 1, t);
	CHECK(f.out_n == 6u && f.out[5] == 0x10u);
	for (size_t i = 0; i < 7u; i++) {		// a byte at a time; a rate out of range is ignored
		pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10""B\1\0\0\0A" + i, 1, t);
	}
	CHECK(baud == 9600u && f.out_n == 7u && f.out[6] == 'A');
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10""B\0\x08\x07\0", 6, t);	// 460800, the highest
	CHECK(baud == 460800u);
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10""B\x01\x08\x07\0", 6, t);
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10""B\x7f\x25\0\0", 6, t);	// 9599
	CHECK(baud == 460800u && f.out_n == 7u);
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10P\0", 3, t);
	CHECK(f.supply == 0);
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10P\1", 3, t);
	CHECK(f.supply == 1 && f.out_n == 7u);
	module("+READY\r\n\xa5", 9);
	pkt_bt_poll(&b, true, t += 5);			// the service leaves the module alone
	pkt_bt_poll(&b, false, t);
	CHECK(f.supply == 1 && b.readies <= 1u);
	CHECK(pkt_bt_tunnel_out(&b, o, sizeof(o), t) == 9u && o[8] == 0xa5u);
	pkt_bt_tunnel_in(&b, (const uint8_t *)"z\x10Qrest", 7, t);
	CHECK(!b.tunnel && baud == PKT_BT_BAUD && f.supply == 1 && f.out_n == 8u && b.state == PKT_BT_PROBE);
	pkt_bt_poll(&b, true, t += PKT_BT_PROBE_MS);
	CHECK(b.probes == 1u);
	SAY("+VER:ET25_BFDZ_V4K01\r\n");
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.state == PKT_BT_ON && strcmp(b.ver, "ET25_BFDZ_V4K01") == 0);
	CHECK(pkt_bt_tunnel_start(&b, t));		// the computer goes away
	CHECK(pkt_bt_tunnel_out(&b, o, sizeof(o), t + PKT_BT_TUN_IDLE_MS - 1u) == 0 && b.tunnel);
	CHECK(pkt_bt_tunnel_out(&b, o, sizeof(o), t + PKT_BT_TUN_IDLE_MS) == 0 && !b.tunnel && f.supply == 1);
	for (int i = 0; i < 10; i++) {			// a module that doesn't answer
		pkt_bt_poll(&b, true, t += PKT_BT_TUN_IDLE_MS);
	}
	CHECK(b.state == PKT_BT_ABSENT && f.supply == 0 && pkt_bt_tunnel_start(&b, t));
	pkt_bt_tunnel_in(&b, (const uint8_t *)"\x10P\1", 3, t);
	CHECK(f.supply == 1);
}

int main(void)
{
	test_start();
	test_probe();
	test_link();
	test_payload();
	test_out();
	test_again();
	test_spp();
	test_term();
	test_moved();
	test_log();
	test_off();
	test_tunnel();
	printf("test_bt: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
