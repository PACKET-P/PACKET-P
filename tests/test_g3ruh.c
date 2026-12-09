// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
#define _GNU_SOURCE	// memmem, M_PI
// 9600 GFSK AX.25, G3RUH (src/pkt/pkt_g3ruh.c): the scrambler against its polynomial, NRZI and HDLC (RadioFoundry's
// hdlc.c) as the transmit builder uses them, the burst back through the bit-level receiver (either polarity, any
// scrambler state), and pdn-soundmodem's own fsk9600 transmissions (ref/pdn-soundmodem/samples: NinoTNC mode 0)
// through the radio's whole receiver, pkt_gfsk at 24 kHz.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/pkt/pkt_g3ruh.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rs = 0x5EED;
static uint32_t rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 17;
	rs ^= rs << 5;
	return rs;
}

static void call(uint8_t *a, const char *c, int ssid, bool last, bool cbit)
{
	size_t l = strlen(c);
	for (int i = 0; i < 6; i++) {
		a[i] = (uint8_t)((i < (int)l ? c[i] : ' ') << 1);
	}
	a[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0) | (cbit ? 0x80 : 0));
}

// A UI frame with info bytes of anything (0xFF runs make stuffing), or a UA (15 bytes: no PID, connected mode)
static size_t frame(uint8_t *f, size_t info, bool ua)
{
	call(f, "Q1ABC", 4, false, !ua);
	call(f + 7, "M0XYZ", 1, true, ua);
	size_t n = 14;
	if (ua) {
		f[n++] = 0x73;
		return n;
	}
	f[n++] = 0x03;
	f[n++] = 0xF0;
	for (size_t i = 0; i < info; i++) {
		f[n++] = (rnd() & 3) == 0 ? 0xFF : (uint8_t)rnd();
	}
	return n;
}

static uint8_t got[16][PKT_AX25_MAX];
static size_t got_n[16];
static unsigned ngot;
static void on_frame(const uint8_t *ax25, size_t n, void *ctx)
{
	(void)ctx;
	if (ngot < 16) {
		memcpy(got[ngot], ax25, n);
		got_n[ngot] = n;
	}
	ngot++;
}

// The scrambler is x^17 + x^12 + 1: its free-running register has the polynomial's maximal period, an impulse runs
// out as y[n] = y[n-12] ^ y[n-17], and the descrambler takes any start
static void test_scrambler(void)
{
	uint32_t s = 1;
	unsigned period = 0;
	do {
		(void)pkt_g3ruh_scramble(&s, 0);
		s &= 0x1FFFFu;
		period++;
	} while (s != 1 && period < 300000u);
	CHECK(period == 131071u, "period %u, want 2^17 - 1", period);

	uint8_t y[200];
	s = 0;
	for (int i = 0; i < 200; i++) {
		y[i] = (uint8_t)pkt_g3ruh_scramble(&s, i == 0);
	}
	bool rec = y[0] == 1;
	for (int i = 1; i < 200; i++) {
		unsigned want = (i >= 12 ? y[i - 12] : 0u) ^ (i >= 17 ? y[i - 17] : 0u);
		rec = rec && y[i] == want;
	}
	CHECK(rec && y[12] == 1 && y[17] == 1 && y[11] == 0 && y[16] == 0, "impulse response");

	uint32_t tx = rnd(), rx = rnd();	// unrelated states
	bool same = true;
	for (int i = 0; i < 5000; i++) {
		unsigned b = rnd() & 1u;
		unsigned o = pkt_g3ruh_descramble(&rx, pkt_g3ruh_scramble(&tx, b));
		if (i >= 17) {
			same = same && o == b;
		}
	}
	CHECK(same, "descrambler in step after 17 bits");
	// An inverted channel descrambles to inverted bits (NRZI then reads the same changes)
	tx = 0;
	rx = 0x1234;
	same = true;
	for (int i = 0; i < 5000; i++) {
		unsigned b = rnd() & 1u;
		unsigned o = pkt_g3ruh_descramble(&rx, pkt_g3ruh_scramble(&tx, b) ^ 1u);
		if (i >= 17) {
			same = same && o == (b ^ 1u);
		}
	}
	CHECK(same, "inverted in, inverted out");
}

static unsigned tone(const uint8_t *t, uint32_t i)
{
	return hdlc_tone_bit(t, i) ? 1u : 0u;
}

// NRZI (a 0 changes the level), bit stuffing and the FCS as the builder takes them from hdlc.c
static void test_hdlc(void)
{
	CHECK(ax25_fcs((const uint8_t *)"123456789", 9) == 0x906Eu, "FCS: CRC-16/X.25's check value 0x%04X",
	      ax25_fcs((const uint8_t *)"123456789", 9));
	uint8_t t[64];
	hdlc_enc_t e;
	hdlc_enc_init(&e, t, sizeof(t));
	CHECK(hdlc_enc_flags(&e, 2), "flags");
	// 0x7E LSB first is 0 1 1 1 1 1 1 0: from level 1, the 0s change it
	static const unsigned want[16] = {0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1};
	bool ok = e.nbits == 16;
	for (unsigned i = 0; i < 16; i++) {
		ok = ok && tone(t, i) == want[i];
	}
	CHECK(ok, "NRZI flags");
	// Stuffing: 0xFF bytes give five 1s then a 0, never six
	uint8_t f[20];
	call(f, "Q1ABC", 0, false, true);
	call(f + 7, "M0XYZ", 0, true, false);
	f[14] = 0x03;
	f[15] = 0xF0;
	memset(f + 16, 0xFF, 4);
	uint32_t at = e.nbits;
	CHECK(hdlc_enc_frame(&e, f, sizeof(f)), "frame");
	unsigned ones = 0, most = 0, level = tone(t, at - 1);
	for (uint32_t i = at; i < e.nbits; i++) {
		unsigned b = tone(t, i) == level;	// NRZI back: no change = 1
		level = tone(t, i);
		ones = b ? ones + 1 : 0;
		most = ones > most ? ones : most;
	}
	CHECK(most == 5, "stuffed: at most five 1s in a row (%u)", most);
	CHECK(e.nbits - at > (20u + 2u) * 8u, "stuff bits added (%u bits for 22 bytes)", (unsigned)(e.nbits - at));
	// Back through the decoder: the frame, its FCS checked and dropped
	hdlc_enc_flags(&e, 1);
	hdlc_dec_t d;
	hdlc_dec_init(&d);
	size_t n = 0;
	for (uint32_t i = 0; i < e.nbits; i++) {
		size_t k = hdlc_dec_bit(&d, tone(t, i) != 0);
		n = k ? k : n;
	}
	CHECK(n == sizeof(f) && memcmp(d.buf, f, n) == 0 && d.frames == 1, "decoded (%zu bytes)", n);
}

static uint8_t syms[6144];

static unsigned sym_bit(const uint8_t *s, size_t i)
{
	return ((s[i >> 2] >> (6u - 2u * (i & 3u))) & 3u) == 1u ? 1u : 0u;	// 01 +3: 1, 11 -3: 0
}

// Bursts through the bit-level receiver: each frame back once, either polarity
static void test_burst(void)
{
	static uint8_t fd[4][PKT_AX25_MAX];
	const uint8_t *fp[4];
	size_t fl[4];
	for (int trial = 0; trial < 40; trial++) {
		unsigned nf = 1u + (unsigned)trial % 4u;
		for (unsigned i = 0; i < nf; i++) {
			fl[i] = frame(fd[i], (size_t)(rnd() % 200u), (rnd() % 5u) == 0);
			fp[i] = fd[i];
		}
		size_t ns = pkt_g3ruh_tx_build(fp, fl, nf, (uint16_t)(rnd() % 120u), syms, sizeof(syms));
		CHECK(ns > 0, "build %u frames", nf);
		bool okform = true;
		for (size_t i = 0; i < ns; i++) {
			unsigned d = (syms[i >> 2] >> (6u - 2u * (i & 3u))) & 3u;
			okform = okform && (d == 1u || d == 3u);
		}
		CHECK(okform, "symbols are +3 or -3");
		bool inv = trial & 1;
		static pkt_g3ruh_rx_t g;
		pkt_g3ruh_rx_init(&g, on_frame, NULL);
		g.sr = rnd();	// whatever the receiver held
		ngot = 0;
		unsigned busy = 0, pre = 0;
		for (size_t i = 0; i < ns; i++) {
			unsigned f = pkt_g3ruh_rx_bit(&g, sym_bit(syms, i) ^ (inv ? 1u : 0u));
			busy += (f & PKT_GFSK_SINK_BUSY) != 0;
			pre += (f & PKT_GFSK_SINK_PREAMBLE) != 0;
		}
		bool all = ngot == nf;
		for (unsigned i = 0; all && i < nf; i++) {
			all = got_n[i] == fl[i] && memcmp(got[i], fp[i], fl[i]) == 0;
		}
		CHECK(all, "trial %d: %u frames back of %u (%s)", trial, ngot, nf, inv ? "inverted" : "upright");
		CHECK(busy > ns / 2u && pre >= 4u && g.syncs >= 1u && g.bad_frames == 0 && g.frames == nf,
		      "trial %d: busy %u of %zu bits, %u preamble flags, %u syncs, %u bad", trial, busy, ns, pre,
		      (unsigned)g.syncs, (unsigned)g.bad_frames);
	}
	// The preamble: TXDELAY of flags at 9600 bit/s (at least 8)
	uint8_t f[40];
	size_t l = frame(f, 10, false);
	const uint8_t *p1[1] = {f};
	size_t a = pkt_g3ruh_tx_build(p1, &l, 1, 0, syms, sizeof(syms));
	size_t b = pkt_g3ruh_tx_build(p1, &l, 1, 100, syms, sizeof(syms));
	CHECK(b - a == 120u * 8u - PKT_G3RUH_MIN_FLAGS * 8u, "100 ms of flags: %zu more bits than the minimum", b - a);
	// Too long, too short, no room
	static uint8_t big[HDLC_BUF_MAX];
	size_t bl = sizeof(big) - 1u;
	memcpy(big, f, 16);
	const uint8_t *pb[1] = {big};
	CHECK(pkt_g3ruh_tx_build(pb, &bl, 1, 0, syms, sizeof(syms)) == 0, "a frame over HDLC_BUF_MAX refused");
	size_t sl = 14;
	CHECK(pkt_g3ruh_tx_build(p1, &sl, 1, 0, syms, sizeof(syms)) == 0, "under two addresses and a control refused");
	CHECK(pkt_g3ruh_tx_build(p1, &l, 1, 1000, syms, 600) == 0, "no room: 0");
	// The longest frame at the default 300 ms TXDELAY in the radio's 1536-byte buffer
	bl = HDLC_BUF_MAX - 2u;
	for (size_t i = 16; i < bl; i++) {
		big[i] = 0xFF;	// stuffing at its worst
	}
	CHECK(pkt_g3ruh_tx_build(pb, &bl, 1, 300, syms, 1536) > 0, "a full frame after 300 ms fits 1536 bytes");
	// Noise: no frames, no DCD
	static pkt_g3ruh_rx_t g;
	pkt_g3ruh_rx_init(&g, on_frame, NULL);
	ngot = 0;
	unsigned busy = 0, pre = 0;
	for (int i = 0; i < 9600 * 30; i++) {
		unsigned fl2 = pkt_g3ruh_rx_bit(&g, rnd() & 1u);
		busy += (fl2 & PKT_GFSK_SINK_BUSY) != 0;
		pre += (fl2 & PKT_GFSK_SINK_PREAMBLE) != 0;
	}
	printf("  30 s of random bits: %u frames, busy %u bits, %u flag pairs, %u counted bad\n", ngot, busy, pre,
	       (unsigned)g.bad_frames);
	CHECK(ngot == 0 && busy < 9600u && pre < 20u, "noise: %u frames, busy %u bits, %u flag pairs", ngot, busy, pre);
}

// --- pdn-soundmodem's transmissions (48 kHz WAV) through the radio's receiver at 24 kHz ---
static int16_t *wav_read(const char *path, uint32_t *n, uint32_t *rate)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return NULL;
	}
	uint8_t h[12];
	int16_t *s = NULL;
	if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
		fclose(f);
		return NULL;
	}
	uint16_t ch = 0, bits = 0;
	for (;;) {
		uint8_t c[8];
		if (fread(c, 1, 8, f) != 8) {
			break;
		}
		uint32_t len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
		if (!memcmp(c, "fmt ", 4)) {
			uint8_t fm[40];
			if (len > sizeof(fm) || fread(fm, 1, len, f) != len) {
				break;
			}
			ch = (uint16_t)(fm[2] | fm[3] << 8);
			*rate = fm[4] | fm[5] << 8 | fm[6] << 16 | (uint32_t)fm[7] << 24;
			bits = (uint16_t)(fm[14] | fm[15] << 8);
		} else if (!memcmp(c, "data", 4)) {
			if (bits != 16 || ch == 0) {
				break;
			}
			s = malloc(len);
			if (s == NULL || fread(s, 1, len, f) != len) {
				free(s);
				s = NULL;
				break;
			}
			*n = len / 2u / ch;
			for (uint32_t i = 0; i < *n; i++) {
				s[i] = s[i * ch];	// the first channel
			}
			break;
		} else {
			fseek(f, (long)(len + (len & 1u)), SEEK_CUR);
		}
	}
	fclose(f);
	return s;
}

// 48 kHz to 24 kHz (a windowed-sinc low-pass at 10 kHz), scaled to a peak of `peak_to` counts (12000 as
// tools/corpus_check.py does; 3000 for the noise ladder: test_air's channel gives 1000 counts a kHz, the 3 kHz
// deviation 3000, and the peak is at least the steady level, so the ladder's SNR is if anything pessimistic)
static size_t half_rate(const int16_t *in, uint32_t n, int16_t *out, double peak_to, double sigma)
{
	enum { H = 24 };
	double h[2 * H + 1], sum = 0;
	for (int i = -H; i <= H; i++) {
		double x = 2 * M_PI * 10000.0 / 48000.0 * i, w = 0.54 + 0.46 * cos(M_PI * i / H);
		h[i + H] = (i ? sin(x) / x : 1) * w;
		sum += h[i + H];
	}
	double peak = 1;
	size_t m = 0;
	static double tmp[48000 * 30];
	for (uint32_t j = 0; j < n && m < sizeof(tmp) / sizeof(tmp[0]); j += 2) {
		double v = 0;
		for (int i = -H; i <= H; i++) {
			long k = (long)j + i;
			v += (k >= 0 && k < (long)n ? in[k] : 0) * h[i + H];
		}
		tmp[m++] = v / sum;
		peak = fabs(v / sum) > peak ? fabs(v / sum) : peak;
	}
	for (size_t i = 0; i < m; i++) {
		double g = sigma > 0 ? sigma * sqrt(-2 * log((rnd() + 1.0) / 4294967297.0)) *
						cos(2 * M_PI * (rnd() + 1.0) / 4294967297.0) : 0;
		out[i] = (int16_t)lround(peak_to > 0 ? tmp[i] * peak_to / peak + g : tmp[i]);
	}
	return m;
}

static unsigned pdn_sample(const char *path, unsigned want, const char *text, double sigma)
{
	uint32_t n = 0, rate = 0;
	int16_t *s = wav_read(path, &n, &rate);
	if (s == NULL) {
		printf("  %s: missing (not counted)\n", path);
		return want;
	}
	CHECK(rate == 48000, "%s: %u Hz", path, rate);
	static int16_t x[48000 * 30];
	// sigma < 0: as recorded (a file whose level is already the channel model's)
	size_t m = half_rate(s, n, x, sigma > 0 ? 3000.0 : sigma < 0 ? 0.0 : 12000.0, sigma > 0 ? sigma : 0);
	free(s);
	static pkt_gfsk_rx_t r;
	pkt_gfsk_rx_init_g3ruh(&r, on_frame, NULL);
	ngot = 0;
	for (size_t at = 0; at < m; at += 128) {
		pkt_gfsk_rx(&r, x + at, m - at < 128 ? m - at : 128);
	}
	bool has = text == NULL;
	for (unsigned i = 0; i < ngot && i < 16; i++) {
		if (text != NULL && got_n[i] > 16 && memmem(got[i], got_n[i], text, strlen(text)) != NULL) {
			has = true;
		}
	}
	const pkt_g3ruh_rx_t *g = pkt_gfsk_g3ruh(&r);
	if (sigma != 0) {
		return ngot;
	}
	printf("  %s: %u frames (want %u), %u flag runs, %u bad, %u preamble flag pairs\n", path, ngot, want,
	       (unsigned)g->syncs, (unsigned)g->bad_frames, (unsigned)r.pre_hits);
	CHECK(ngot == want && has, "%s: %u frames of %u%s", path, ngot, want, has ? "" : ", text missing");
	return ngot;
}

int main(int argc, char **argv)
{
	if (argc > 1) {	// decode these 48 kHz WAVs as recorded (tools/g3ruh_interop.sh): frames out of each
		for (int i = 1; i < argc; i++) {
			unsigned n = pdn_sample(argv[i], 0, NULL, -1);
			printf("%s: the radio's receiver decoded %u\n", argv[i], n);
		}
		return 0;
	}
	test_scrambler();
	test_hdlc();
	test_burst();
	static const char mode0[] = "../ref/pdn-soundmodem/samples/pdn/pdn-mode00-fsk9600-50ms-48k.wav";
	pdn_sample(mode0, 10, "PDN", 0);
	pdn_sample("../ref/pdn-soundmodem/samples/demo/02-fsk9600-aprs-status.wav", 1,
		   ">pdn-soundmodem 9600 G3RUH GFSK demo de M0LTE", 0);
	// pdn-soundmodem's frames (50 ms TXDELAY, 10 to 200 bytes) with noise added at the copy, as test_air's ladder
	printf("  pdn-soundmodem's mode 0 file with noise (peak 3000 counts):\n");
	static const double sig[] = {200, 400, 600, 800, 1000, 1200};
	for (size_t i = 0; i < sizeof(sig) / sizeof(sig[0]); i++) {
		unsigned k = pdn_sample(mode0, 10, NULL, sig[i]);
		printf("    noise sigma %4.0f (SNR %4.1f dB on 3000 counts): %2u of 10\n", sig[i], 20 * log10(3000 / sig[i]), k);
		if (sig[i] <= 400) {
			CHECK(k == 10, "pdn's frames at sigma %.0f: %u of 10", sig[i], k);
		}
	}
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
