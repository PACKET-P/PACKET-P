// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The pager's receiver (src/pkt/pkt_pocsag.c) on pages from pkt_pocsag_tx.c through a simulated discriminator
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/pkt/pkt_pocsag.h"
#include "../src/pkt/pkt_pocsag_tx.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static pkt_pocsag_page_t got[16];
static unsigned ngot;
static void on_page(void *ctx, const pkt_pocsag_page_t *p)
{
	(void)ctx;
	if (ngot < 16u)
		got[ngot] = *p;
	ngot++;
}

static double gauss(void)
{
	double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
	return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

// FM at 48 kHz: the symbols as frequency, noise on the complex baseband, a 12.5 kHz channel filter, a discriminator, 8 kHz
typedef struct { double dev, offset, ppm, cnr_db; int invert; uint16_t baud; } ch_t;
#define FS 48000.0
static void air(pkt_pocsag_rx_t *r, const uint8_t *bits, size_t nbits, const ch_t *c, double lead_s, double tail_s)
{
	enum { TAPS = 61 };
	static double h[TAPS];
	double sum = 0;
	for (int i = 0; i < TAPS; i++) {
		double x = i - TAPS / 2, w = 0.54 + 0.46 * cos(2 * M_PI * x / TAPS);
		h[i] = (x == 0 ? 1 : sin(2 * M_PI * 6000 / FS * x) / (2 * M_PI * 6000 / FS * x)) * w;
		sum += h[i];
	}
	double zi[TAPS] = { 0 }, zq[TAPS] = { 0 }, ph = 0, pi = 1, pq = 0, acc = 0, lp = 0;
	double rate = c->baud * (1 + c->ppm * 1e-6);
	long pre = (long)(lead_s * FS), n = pre + (long)(nbits / rate * FS) + (long)(tail_s * FS);
	double sd = sqrt(pow(10, -c->cnr_db / 10) * FS / 12000 / 2);
	int16_t out[64];
	size_t no = 0;
	for (long k = 0; k < n; k++) {
		long b = (long)((k - pre) * rate / FS);
		int on = k >= pre && b < (long)nbits;
		double f = on ? (((bits[b / 8] >> (7 - b % 8)) & 1) ? -c->dev : c->dev) * (c->invert ? -1 : 1) : 0;
		lp += (f - lp) * 0.35;		// the transmitter's shaping
		ph = fmod(ph + 2 * M_PI * (lp + c->offset) / FS, 2 * M_PI);
		memmove(zi + 1, zi, sizeof(zi) - sizeof(zi[0]));
		memmove(zq + 1, zq, sizeof(zq) - sizeof(zq[0]));
		zi[0] = (on ? cos(ph) : 0) + sd * gauss();
		zq[0] = (on ? sin(ph) : 0) + sd * gauss();
		double i = 0, q = 0;
		for (int t = 0; t < TAPS; t++) {
			i += h[t] * zi[t];
			q += h[t] * zq[t];
		}
		acc += atan2(q * pi - i * pq, i * pi + q * pq);
		pi = i;
		pq = q;
		if (k % 6 == 5) {
			out[no++] = (int16_t)(acc * 4000);
			acc = 0;
			if (no == 64) {
				pkt_pocsag_rx(r, out, no);
				no = 0;
			}
		}
	}
	pkt_pocsag_rx(r, out, no);
}

static uint8_t bits[(PKT_POCSAG_TX_BITS + 7) / 8 * 2], syms[40000];

static unsigned run(uint32_t ric, uint8_t func, uint8_t kind, const char *text, const ch_t *c, unsigned times)
{
	unsigned ok = 0;
	size_t n = pkt_pocsag_tx_bits(ric, func, kind, text, bits, sizeof(bits));
	CHECK(n != 0, "encode %s", text);
	for (unsigned t = 0; t < times; t++) {
		pkt_pocsag_rx_t r;
		CHECK(pkt_pocsag_rx_init(&r, c->baud, on_page, NULL), "init %u", c->baud);
		ngot = 0;
		air(&r, bits, n, c, 0.05, 0.1);
		ok += ngot == 1 && got[0].ric == ric && got[0].func == func && got[0].kind == kind && got[0].lost == 0 &&
		      strcmp(got[0].text, text) == 0;
	}
	return ok;
}

static void codewords(void)
{
	// The two words the standard gives, both valid codewords
	CHECK(pkt_pocsag_codeword(PKT_POCSAG_IDLE) == PKT_POCSAG_IDLE, "idle");
	CHECK(pkt_pocsag_codeword(PKT_POCSAG_SYNC) == PKT_POCSAG_SYNC, "sync");
	uint32_t w = pkt_pocsag_codeword(0xA5C3F800u), x;
	for (unsigned i = 0; i < 32; i++) {
		x = w ^ (1u << i);
		CHECK(pkt_pocsag_correct(&x) == 1 && x == w, "one error at %u", i);
		for (unsigned j = i + 1; j < 32; j++) {
			x = w ^ (1u << i) ^ (1u << j);
			CHECK(pkt_pocsag_correct(&x) == 2 && x == w, "two errors at %u %u", i, j);
		}
	}
	x = w ^ 7u;
	CHECK(pkt_pocsag_correct(&x) != 0, "three errors never pass as none");
}

int main(void)
{
	static const uint16_t bauds[] = { 512, 1200, 2400 };
	char lng[PKT_POCSAG_TEXT_MAX + 1];
	srand(1);
	codewords();
	for (unsigned i = 0; i < sizeof(lng) - 1; i++)
		lng[i] = (char)('A' + i % 26);
	lng[sizeof(lng) - 1] = 0;
	for (unsigned b = 0; b < 3; b++) {
		ch_t c = { .dev = 4500, .cnr_db = 25, .baud = bauds[b] };
		CHECK(run(88, 3, PKT_POCSAG_ALPHA, "PACKET/P test page", &c, 1) == 1, "%u: text", c.baud);
		CHECK(run(PKT_POCSAG_RIC_MAX, 1, PKT_POCSAG_ALPHA, lng, &c, 1) == 1, "%u: long text, last frame", c.baud);
		CHECK(run(1234567, 0, PKT_POCSAG_NUMERIC, "01234 56789-U*()", &c, 1) == 1, "%u: numeric", c.baud);
		CHECK(run(8, 2, PKT_POCSAG_TONE, "", &c, 1) == 1, "%u: tone only", c.baud);
		c.invert = 1;
		CHECK(run(2007, 3, PKT_POCSAG_ALPHA, "Inverted", &c, 1) == 1, "%u: inverted", c.baud);
		c.offset = 1200;
		c.ppm = 100;
		CHECK(run(2007, 3, PKT_POCSAG_ALPHA, "Off frequency", &c, 1) == 1, "%u: 1.2 kHz off, clock 100 ppm fast", c.baud);
		c.offset = -1200;
		c.ppm = -100;
		CHECK(run(2007, 3, PKT_POCSAG_ALPHA, lng, &c, 1) == 1, "%u: -1.2 kHz, 100 ppm slow, long", c.baud);
		c = (ch_t){ .dev = 2500, .cnr_db = 20, .baud = bauds[b] };
		CHECK(run(2007, 3, PKT_POCSAG_ALPHA, "Narrow", &c, 1) == 1, "%u: 2.5 kHz deviation", c.baud);
		for (int db = 14; db >= 4; db -= 2) {
			c = (ch_t){ .dev = 4500, .cnr_db = db, .offset = 300, .baud = bauds[b] };
			unsigned ok = run(88, 3, PKT_POCSAG_ALPHA, "The quick brown fox jumps over 13 dogs", &c, 20);
			printf("%4u baud, CNR %2d dB (12 kHz): %u/20\n", c.baud, db, ok);
			CHECK(db < 12 || ok >= 19, "%u baud at %d dB: %u of 20", c.baud, db, ok);
		}
	}
	// Two pages back to back in one transmission, and a page joined in the preamble's last 100 ms
	pkt_pocsag_rx_t r;
	ch_t c = { .dev = 4500, .cnr_db = 25, .baud = 1200 };
	// 0x7F stays in the text: it is the '~' of a DAPNET rubric (pkt_rubric.h)
	CHECK(run(4520, 3, PKT_POCSAG_ALPHA, ";$Tusb\x7f" "f", &c, 1) == 1, "0x7F kept");
	size_t n = pkt_pocsag_tx_bits(3, 3, PKT_POCSAG_ALPHA, "one", bits, sizeof(bits));
	uint8_t two[1024];
	size_t m = pkt_pocsag_tx_bits(4, 3, PKT_POCSAG_ALPHA, "two", two, sizeof(two)) - PKT_POCSAG_PREAMBLE;
	memcpy(bits + n / 8, two + PKT_POCSAG_PREAMBLE / 8, m / 8);
	pkt_pocsag_rx_init(&r, 1200, on_page, NULL);
	ngot = 0;
	air(&r, bits, n + m, &c, 0, 0.1);
	CHECK(ngot == 2 && got[0].ric == 3 && got[1].ric == 4 && !strcmp(got[1].text, "two"), "two pages: %u", ngot);
	pkt_pocsag_rx_init(&r, 1200, on_page, NULL);
	ngot = 0;
	air(&r, bits + (PKT_POCSAG_PREAMBLE - 120) / 8, n + m - (PKT_POCSAG_PREAMBLE - 120), &c, 0, 0);
	CHECK(!pkt_pocsag_rx_busy(&r) || r.in_batch, "end");
	pkt_pocsag_rx_end(&r);
	CHECK(ngot == 2 && !pkt_pocsag_rx_busy(&r), "joined in the preamble: %u", ngot);
	// Noise alone, 10 minutes of it at 1200 baud: no pages, and few preambles to hold Scan
	pkt_pocsag_rx_init(&r, 1200, on_page, NULL);
	ngot = 0;
	for (unsigned k = 0; k < 600 * 125; k++) {
		int16_t s[64];
		for (unsigned i = 0; i < 64; i++)
			s[i] = (int16_t)(6000 * gauss());
		pkt_pocsag_rx(&r, s, 64);
	}
	printf("noise, 10 min: %u pages, %u preambles, %u syncs\n", ngot, r.stats.preambles, r.stats.syncs);
	CHECK(ngot == 0 && r.stats.preambles <= 3, "noise: %u pages, %u preambles", ngot, r.stats.preambles);
	// The modulator's symbols: 1200 baud is a byte a bit; 512 keeps every bit's length to a symbol
	n = pkt_pocsag_tx_bits(88, 3, PKT_POCSAG_ALPHA, "sym", bits, sizeof(bits));
	CHECK(pkt_pocsag_tx_syms(bits, n, 1200, syms, sizeof(syms)) == 4 * n && syms[0] == 0xFF && syms[1] == 0x55, "1200 symbols");
	CHECK(pkt_pocsag_tx_syms(bits, n, 512, syms, sizeof(syms)) == (n * 4800 + 511) / 512, "512 symbols");
	CHECK(pkt_pocsag_tx_syms(bits, n, 1200, syms, 100) == 0 && !pkt_pocsag_rx_init(&r, 300, NULL, NULL), "refused");
	CHECK(pkt_pocsag_tx_bits(88, 0, PKT_POCSAG_NUMERIC, "ABC", bits, sizeof(bits)) == 0, "letters aren't numeric");
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
