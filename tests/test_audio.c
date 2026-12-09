// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The FM audio path modems end to end at 8 kHz: our modulator, a channel (fractional delay and a clock error by
// band-limited resampling, either polarity, noise, optionally the voice path's filtering: de-emphasis and a 300 Hz
// high pass), our demodulator. Also writes WAV files of clean bursts (tests/build/wav/) for the independent
// decoders (pymodem, run on the VM: tools/pymodem_check.sh).
#define _DEFAULT_SOURCE	// M_PI
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/pkt/pkt_gfsk.h"
#include "core/pkt/pkt_il2p_rx.h"
#include "core/pkt/pkt_qpsk.h"
#include "core/pkt/pkt_afsk_il2p.h"
#include "aprs/afsk.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rs = 0xBADC0DE;
static uint32_t rnd(void)
{
	rs ^= rs << 13;
	rs ^= rs >> 17;
	rs ^= rs << 5;
	return rs;
}
static double gauss(void)
{
	double u = (rnd() + 1.0) / 4294967297.0, v = (rnd() + 1.0) / 4294967297.0;
	return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

#define MAXS	200000
static int16_t txs[MAXS], rxs[MAXS];
static size_t ntx, nrx;

// --- Channel ---
typedef struct {
	double delay;		// samples
	double ppm;
	bool invert;
	double sigma;		// noise, counts
	bool voice;		// the voice band: 300 Hz high pass and 3 kHz low pass, two poles each (pre- and
				// de-emphasis cancelling, as mic to speaker)
	double gain;
	bool deemph;		// de-emphasis alone (one end flat): 6 dB/octave from 300 Hz
} chan_t;

static void channel(const chan_t *c)
{
	static double x[MAXS + 2000];
	size_t lead = 800;	// 100 ms of quiet carrier either side
	size_t n = ntx + 2 * lead;
	memset(x, 0, sizeof(x));
	for (size_t i = 0; i < ntx; i++) {
		x[lead + i] = txs[i];
	}
	// Band-limited resample: output sample j is input time (j - delay) * (1 + ppm)
	nrx = 0;
	double de = 0, h1 = 0, x1 = 0, h2 = 0, x2 = 0, l1 = 0, l2 = 0;
	const double a = exp(-2 * M_PI * 300 / 8000.0), b = exp(-2 * M_PI * 3000 / 8000.0);
	for (size_t j = 0; j < n && nrx < MAXS; j++) {
		double t = ((double)j - c->delay) * (1 + c->ppm * 1e-6);
		long t0 = (long)floor(t);
		double v = 0;
		for (long k = t0 - 16; k <= t0 + 16; k++) {
			if (k < 0 || k >= (long)n) {
				continue;
			}
			double d = t - k, w = 0.5 + 0.5 * cos(M_PI * d / 17);
			v += x[k] * (fabs(d) < 1e-9 ? 1 : sin(M_PI * d) / (M_PI * d)) * w;
		}
		if (c->deemph) {
			de = a * de + (1 - a) * v;
			v = de * 3.0;	// about unity at 1 kHz
		}
		if (c->voice) {
			h1 = a * (h1 + v - x1);
			x1 = v;
			h2 = a * (h2 + h1 - x2);
			x2 = h1;
			l1 = b * l1 + (1 - b) * h2;
			l2 = b * l2 + (1 - b) * l1;
			v = l2;
		}
		v = (c->invert ? -v : v) * c->gain + c->sigma * gauss();
		rxs[nrx++] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

// --- Frames ---
static void call(uint8_t *a, const char *c, int ssid, bool last, bool cbit)
{
	size_t l = strlen(c);
	for (int i = 0; i < 6; i++) {
		a[i] = (uint8_t)((i < (int)l ? c[i] : ' ') << 1);
	}
	a[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0) | (cbit ? 0x80 : 0));
}

static size_t aprs_frame(uint8_t *f, size_t info, bool digis)
{
	call(f, "APDR16", 0, false, true);
	call(f + 7, "M0ABC", 9, !digis, false);
	size_t n = 14;
	if (digis) {
		call(f + 14, "WIDE1", 1, false, false);
		call(f + 21, "WIDE2", 1, true, false);
		n = 28;
	}
	f[n++] = 0x03;
	f[n++] = 0xF0;
	for (size_t i = 0; i < info; i++) {
		f[n++] = (uint8_t)(' ' + rnd() % 95);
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
		got_n[ngot++] = n;
	}
}

static void wav(const char *path, const int16_t *s, size_t n, uint32_t rate)
{
	FILE *f = fopen(path, "wb");
	if (f == NULL) {
		return;
	}
	uint32_t d = (uint32_t)n * 2, r = 36 + d, br = rate * 2;
	uint16_t one = 1, ba = 2, bits = 16;
	uint32_t fmt = 16;
	fwrite("RIFF", 1, 4, f); fwrite(&r, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
	fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f);
	fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f);
	fwrite(s, 2, n, f);
	fclose(f);
}

// --- GFSK ---
static uint8_t burst_buf[4096];
static uint8_t fdat[4][PKT_AX25_MAX];
static const uint8_t *fp[4];
static size_t fl[4];

static void make_frames(unsigned nf)
{
	for (unsigned i = 0; i < nf; i++) {
		fl[i] = aprs_frame(fdat[i], 20 + rnd() % 250, (rnd() & 1) != 0);
		fp[i] = fdat[i];
	}
}

static unsigned count_ok(unsigned nf)
{
	unsigned ok = 0;
	for (unsigned i = 0; i < nf; i++) {
		for (unsigned j = 0; j < ngot; j++) {
			if (got_n[j] == fl[i] && memcmp(got[j], fp[i], fl[i]) == 0) {
				ok++;
				break;
			}
		}
	}
	return ok;
}

static void gfsk_tx(unsigned nf, unsigned pre_ms)
{
	make_frames(nf);
	size_t nb = pkt_il2p_burst(fp, fl, nf, PKT_GFSK_PREAMBLE, pre_ms * 4800u / 8000u, 4, burst_buf, sizeof(burst_buf));
	CHECK(nb > 0, "gfsk burst");
	pkt_gfsk_tx_t t;
	pkt_gfsk_tx_start(&t, burst_buf, nb, 8000);
	ntx = 0;
	size_t k;
	while ((k = pkt_gfsk_tx_pcm(&t, txs + ntx, 256)) != 0) {
		ntx += k;
	}
}

static unsigned gfsk_run(unsigned nf, const chan_t *c)
{
	static pkt_gfsk_rx_t r;
	gfsk_tx(nf, 50);
	channel(c);
	ngot = 0;
	pkt_gfsk_rx_init(&r, on_frame, NULL);
	for (size_t at = 0; at < nrx; at += 256) {
		pkt_gfsk_rx(&r, rxs + at, nrx - at < 256 ? nrx - at : 256);
	}
	return count_ok(nf);
}

static void test_gfsk(void)
{
	printf("GFSK 4800, FM audio path:\n");
	// The modulator's own levels: a run of ones at the amplitude, the peak no higher
	gfsk_tx(1, 50);
	int16_t pk = 0;
	for (size_t i = 0; i < ntx; i++) {
		pk = (int16_t)(abs(txs[i]) > pk ? abs(txs[i]) : pk);
	}
	CHECK(pk <= 8100 && pk >= 7000, "gfsk peak %d", pk);
	wav("build/wav/gfsk4800.wav", txs, ntx, 8000);

	chan_t c = {0.37, 0, false, 0, false, 1, false};
	unsigned ok = gfsk_run(3, &c);
	CHECK(ok == 3, "clean: %u of 3", ok);
	c.invert = true;
	ok = gfsk_run(3, &c);
	CHECK(ok == 3, "inverted: %u of 3", ok);
	c = (chan_t){0.81, 200, false, 0, false, 0.3, false};
	ok = gfsk_run(3, &c);
	CHECK(ok == 3, "200 ppm, low level: %u of 3", ok);
	// Weak: a peak of a few hundred counts, as the DM-32's GFSK level gives (found in DM32EMU's two-radio test)
	c = (chan_t){0.29, 20, true, 0, false, 0.025, false};
	ok = gfsk_run(3, &c);
	CHECK(ok == 3, "weak (peak ~200 counts), inverted: %u of 3", ok);
	c = (chan_t){0.5, 50, false, 0, true, 1, false};
	ok = gfsk_run(3, &c);
	printf("  voice band (300 Hz - 3 kHz), no noise: %u of 3\n", ok);
	static const double sig[] = {400, 800, 1200, 1600, 2000, 2400};
	for (unsigned s = 0; s < sizeof(sig) / sizeof(sig[0]); s++) {
		unsigned tot = 0, totv = 0;
		for (int t = 0; t < 10; t++) {
			c = (chan_t){(rnd() % 100) / 100.0, 30, (t & 1) != 0, sig[s], false, 1, false};
			tot += gfsk_run(1, &c);
			c.voice = true;
			totv += gfsk_run(1, &c);
		}
		printf("  noise sigma %4.0f (SNR %4.1f dB): flat %2u of 10, voice path %2u of 10\n", sig[s],
		       20 * log10(8000 / sig[s]), tot, totv);
		if (sig[s] <= 800) {
			CHECK(tot == 10, "flat sigma %.0f: %u of 10", sig[s], tot);
		}
	}
}

// --- QPSK ---
static void qpsk_tx(unsigned nf, unsigned pre_ms)
{
	make_frames(nf);
	size_t nb = pkt_il2p_burst(fp, fl, nf, PKT_QPSK_PREAMBLE, pre_ms * 3600u / 8000u, 4, burst_buf, sizeof(burst_buf));
	CHECK(nb > 0, "qpsk burst");
	pkt_qpsk_tx_t t;
	pkt_qpsk_tx_start(&t, burst_buf, nb, 12000);
	ntx = 0;
	size_t k;
	while ((k = pkt_qpsk_tx_pcm(&t, txs + ntx, 256)) != 0) {
		ntx += k;
	}
}

static unsigned qpsk_run(unsigned nf, const chan_t *c)
{
	static pkt_qpsk_rx_t r;
	qpsk_tx(nf, 100);
	channel(c);
	ngot = 0;
	pkt_qpsk_rx_init(&r, on_frame, NULL);
	for (size_t at = 0; at < nrx; at += 256) {
		pkt_qpsk_rx(&r, rxs + at, nrx - at < 256 ? nrx - at : 256);
	}
	return count_ok(nf);
}

static void test_qpsk(void)
{
	printf("QPSK 3600, FM audio path:\n");
	qpsk_tx(1, 100);
	int16_t pk = 0;
	for (size_t i = 0; i < ntx; i++) {
		pk = (int16_t)(abs(txs[i]) > pk ? abs(txs[i]) : pk);
	}
	CHECK(pk <= 13000 && pk >= 8000, "qpsk peak %d", pk);
	wav("build/wav/qpsk3600.wav", txs, ntx, 8000);
	chan_t c = {0.37, 0, false, 0, false, 1, false};
	unsigned ok = qpsk_run(3, &c);
	CHECK(ok == 3, "clean: %u of 3", ok);
	c = (chan_t){0.6, 0, true, 0, true, 1, false};
	ok = qpsk_run(3, &c);
	CHECK(ok == 3, "inverted, voice band: %u of 3", ok);
	c = (chan_t){0.81, 200, false, 0, true, 0.3, false};
	ok = qpsk_run(3, &c);
	CHECK(ok == 3, "200 ppm, voice band, low level: %u of 3", ok);
	c = (chan_t){0.2, 0, false, 0, false, 1, true};
	ok = qpsk_run(3, &c);
	printf("  de-emphasis alone (one end flat), no noise: %u of 3\n", ok);
	static const double sig[] = {300, 600, 900, 1200, 1500, 1800};
	for (unsigned s = 0; s < sizeof(sig) / sizeof(sig[0]); s++) {
		unsigned tot = 0, totv = 0;
		for (int t = 0; t < 10; t++) {
			c = (chan_t){(rnd() % 100) / 100.0, 30, (t & 1) != 0, sig[s], false, 1, false};
			tot += qpsk_run(1, &c);
			c.voice = true;
			totv += qpsk_run(1, &c);
		}
		printf("  noise sigma %4.0f (SNR %4.1f dB to the peak): flat %2u of 10, voice band %2u of 10\n", sig[s],
		       20 * log10(12000 / sig[s]), tot, totv);
		if (sig[s] <= 600) {
			CHECK(tot == 10 && totv == 10, "sigma %.0f: %u, %u of 10", sig[s], tot, totv);
		}
	}
}

// --- AFSK 1200 IL2P, on RadioFoundry's Bell 202 modem ---
static uint8_t tones[4096];

static unsigned afsk_run(unsigned nf, const chan_t *c)
{
	static afsk_mod_t m;
	static afsk_demod_t d;
	static pkt_afsk_il2p_rx_t r;
	make_frames(nf);
	uint32_t nbits = pkt_afsk_il2p_tones(fp, fl, nf, 200, tones, sizeof(tones));
	CHECK(nbits > 0, "afsk il2p tones");
	afsk_mod_init(&m, 8000);
	ntx = 0;
	size_t k;
	while ((k = afsk_mod(&m, tones, nbits, 12000, txs + ntx, 256)) != 0) {
		ntx += k;
	}
	channel(c);
	ngot = 0;
	CHECK(afsk_demod_init(&d, 8000, NULL, NULL), "afsk demod init");
	pkt_afsk_il2p_rx_init(&r, on_frame, NULL, &d.bit_hold);
	d.bit_fn = pkt_afsk_il2p_bit;
	d.bit_ctx = &r;
	for (size_t at = 0; at < nrx; at += 256) {
		afsk_demod(&d, rxs + at, nrx - at < 256 ? nrx - at : 256);
	}
	return count_ok(nf);
}

static void test_afsk_il2p(void)
{
	printf("AFSK 1200 IL2P, RadioFoundry's Bell 202 modem:\n");
	chan_t c = {0.37, 0, false, 0, false, 1, false};
	unsigned ok = afsk_run(3, &c);
	CHECK(ok == 3, "clean: %u of 3", ok);
	c = (chan_t){0.6, 200, true, 0, true, 0.3, false};
	ok = afsk_run(3, &c);
	CHECK(ok == 3, "inverted, 200 ppm, voice band, low level: %u of 3", ok);
	c = (chan_t){0.2, 0, false, 0, true, 1, true};
	ok = afsk_run(3, &c);
	CHECK(ok == 3, "de-emphasis (twist): %u of 3", ok);
	static const double sig[] = {1500, 3000, 4500, 6000};
	for (unsigned s = 0; s < sizeof(sig) / sizeof(sig[0]); s++) {
		unsigned tot = 0;
		for (int t = 0; t < 10; t++) {
			c = (chan_t){(rnd() % 100) / 100.0, 30, (t & 1) != 0, sig[s], true, 1, false};
			tot += afsk_run(1, &c);
		}
		printf("  noise sigma %4.0f (SNR %4.1f dB to the peak), voice band: %2u of 10\n", sig[s],
		       20 * log10(12000 / sig[s]), tot);
		if (sig[s] <= 1500) {
			CHECK(tot == 10, "sigma %.0f: %u of 10", sig[s], tot);
		}
	}
}

int main(void)
{
	if (system("mkdir -p build/wav") != 0) {
		return 1;
	}
	test_gfsk();
	test_qpsk();
	test_afsk_il2p();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
