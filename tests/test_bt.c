// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS over Bluetooth (src/pkt/pkt_bt.c) on a fake module: start-up (+READY, the version probe, no module), the link
// (+CONN, +DISC, the all-zero address, +READY, a write without a connection line), a central's writes as binary
// payloads split across reads, the TNC's frames KISS encoded in AT+DATA sends paced by OK, refusals, time-outs, junk
// and long lines, the setting off.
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
static const pkt_bt_io_t io = { io_start, io_supply, io_read, io_write };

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
	CHECK(b.connected && b.conns == 2);
	SAY("+CONN:000000000000\r\n");			// the all-zero address: gone
	pkt_bt_poll(&b, true, t += 10);
	CHECK(!b.connected);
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
	// Refused (+ERR) ends the wait too
	frame(f2, sizeof f2);
	SAY("+ERR:3\r\n");
	pkt_bt_poll(&b, true, t += 5);
	CHECK(b.refused == 1 && SENT("AT+DATA=00,004\r\n\xC0\x00" "B\xC0"));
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

int main(void)
{
	test_start();
	test_probe();
	test_link();
	test_payload();
	test_out();
	test_off();
	printf("test_bt: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
