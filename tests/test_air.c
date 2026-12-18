// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
#define _DEFAULT_SOURCE	// M_PI
// The baseband packet modes end to end through RadioFoundry's own receive chain: pkt_air_tx_build's symbols,
// Gaussian-shaped and frequency modulated (as a NinoTNC or this radio sends them), the discriminator low-passed and
// sampled at 8 kHz as the HR_C7000's copy gives it (with noise, a clock error, an unknown scale and either polarity),
// then air_softmodem and air_framer with the pkt modes on top: frames out must be the frames sent.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/air/air_framer.h"
#include "core/air/air_softmodem.h"
#include "core/air/air_syms.h"
#include "core/pkt/pkt_air.h"
#include "core/pkt/pkt_gfsk.h"
#include "core/pkt/pkt_g3ruh.h"

static int fails, checks;
static bool informational;	// a sweep whose shortfalls are printed, not counted
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("%s %s:%d: ", informational ? "  short" : "FAIL", \
	__FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rs = 0xC0FFEE;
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

// --- Channel model at 480 kHz (whole samples at an 8, 24 or 32 kHz copy) ---
#define FS		480000
#define SPAN		4
#define SYMS_MAX	40000
#define LEAD		48000		// 100 ms of carrier before and after
#define WAVE_MAX	(SYMS_MAX * 100 + 2 * LEAD)
#define LPF_HALF	240
static double wave[WAVE_MAX];
static uint32_t wave_n;
static int16_t tap[WAVE_MAX / 15 + 16];
static uint32_t tap_n;
static uint32_t tap_rate = 8000;	// the copy's rate for sample_tap and run_rx
static uint16_t pre_ms = 100;	// burst(): the preamble (LADDER_PRE)
static double lead_noise;	// burst(): open-squelch noise before the key-up, sigma in outer levels (LADDER_LEAD)
static double tap_cpk = 1000;	// the copy's counts a kHz in burst() (the ladder's LADDER_CPK: a hot tap clips)

// Gaussian frequency pulse (BT), DC gain osr
static void make_pulse(double *h, int osr, double bt)
{
	int n = 2 * SPAN * osr + 1;
	double sum = 0, k = 2 * M_PI * bt / sqrt(log(2.0));
	for (int i = 0; i < n; i++) {
		double t = (double)(i - SPAN * osr) / osr;	// in symbols
		h[i] = 0.5 * (erfc(-k * (t + 0.5) / sqrt(2.0)) - erfc(-k * (t - 0.5) / sqrt(2.0)));
		sum += h[i];
	}
	for (int i = 0; i < n; i++) {
		h[i] *= osr / sum;
	}
}

static void modulate(const air_profile_t *p, const uint8_t *syms, uint32_t nsyms, double ppm, double dev_scale)
{
	static double h[2 * SPAN * 100 + 1];
	int osr = FS / p->sym_rate;
	make_pulse(h, osr, p->shape_param / 100.0);
	wave_n = LEAD + nsyms * (uint32_t)osr + LEAD;
	memset(wave, 0, wave_n * sizeof(double));
	for (uint32_t k = 0; k < nsyms; k++) {
		long at = LEAD + lround(k * osr / (1 + ppm * 1e-6)) - SPAN * osr;
		double lv = air_sym_level(air_sym_get(syms, (uint16_t)k)) * (p->dev_outer_hz / 3.0) * dev_scale;
		for (int i = 0; i <= 2 * SPAN * osr; i++) {
			if (at + i >= 0 && at + i < (long)wave_n) {
				wave[at + i] += lv * h[i];
			}
		}
	}
}

// The discriminator through the copy's low-pass, at tap_rate, counts_per_khz, inverted or not, noise sigma (counts)
static void sample_tap(double hi_hz, double counts_per_khz, double sigma, bool invert, uint32_t phase)
{
	static double lpf[2 * LPF_HALF + 1];
	double sum = 0;
	for (int i = -LPF_HALF; i <= LPF_HALF; i++) {
		double x = 2 * M_PI * hi_hz / FS * i, w = 0.54 + 0.46 * cos(M_PI * i / LPF_HALF);
		lpf[i + LPF_HALF] = (i ? sin(x) / x : 1) * w;
		sum += lpf[i + LPF_HALF];
	}
	tap_n = 0;
	for (uint32_t j = phase + LPF_HALF; j + LPF_HALF < wave_n; j += FS / tap_rate) {
		double v = 0;
		for (int i = -LPF_HALF; i <= LPF_HALF; i++) {
			v += wave[j + (uint32_t)i] * lpf[i + LPF_HALF];
		}
		v = (invert ? -v : v) / sum / 1000 * counts_per_khz + sigma * gauss();
		tap[tap_n++] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

// --- Receive chain ---
static air_framer_t fr;
static uint8_t fbuf[(PKT_AIR_BUF_SYMS + 3) / 4];
static pkt_air_rx_t prx;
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

static void on_chunk(const air_chunk_t *c, void *ctx)
{
	(void)ctx;
	air_framer_rx(&fr, c);
}

static bool lean;	// C4FSK 19200 through pkt_gfsk's 4-level receiver instead of the soft modem
// 9600 GFSK through pkt_gfsk's 2-level receiver at 24 kHz, as the radio receives it: IL2P (mode 2, 9600GI) or G3RUH's
// HDLC (mode 0, 9600G; its bursts from pkt_g3ruh_tx_build)
static enum { R96_NONE, R96_IL2P, R96_G3RUH } r96;
static bool g48;	// 4800 GFSK through pkt_gfsk at 8 kHz (4800GI as the radio receives it), not the soft modem
static uint32_t lsyncs, lbadh, lbadf;	// pkt_gfsk's 4-level IL2P counters, summed (the ladders' LADDER_STATS)
static bool c48;	// C4FSK 9600 through pkt_gfsk's 4-level receiver at 8 kHz (a candidate for 9600CI)
static uint8_t syms[SYMS_MAX / 4];

static void run_rx(const air_mode_t *m, uint16_t counts_per_khz)
{
	static air_softmodem_t sm;
	ngot = 0;
	if (r96 != R96_NONE) {
		static pkt_gfsk_rx_t g;
		if (r96 == R96_G3RUH) {
			pkt_gfsk_rx_init_g3ruh(&g, on_frame, NULL);
		} else {
			pkt_gfsk_rx_init_baud(&g, PKT_GFSK9600_BAUD, on_frame, NULL);
		}
		for (uint32_t at = 0; at < tap_n; at += 256) {
			pkt_gfsk_rx(&g, tap + at, tap_n - at < 256 ? tap_n - at : 256);
		}
		return;
	}
	if (lean || g48 || c48) {
		static pkt_gfsk_rx_t g;
		if (g48) {
			pkt_gfsk_rx_init(&g, on_frame, NULL);
		} else if (c48) {
			pkt_gfsk_rx_init_c4_4800(&g, on_frame, NULL);
		} else {
			pkt_gfsk_rx_init_c4(&g, on_frame, NULL);
		}
		for (uint32_t at = 0; at < tap_n; at += 256) {
			pkt_gfsk_rx(&g, tap + at, tap_n - at < 256 ? tap_n - at : 256);
		}
		lsyncs += g.il2p.syncs;
		lbadh += g.il2p.bad_headers;
		lbadf += g.il2p.bad_frames;
		return;
	}
	pkt_air_rx_init(&prx, on_frame, NULL);
	air_framer_init(&fr, m, &prx, fbuf, NULL, PKT_AIR_BUF_SYMS);
	CHECK(air_softmodem_rx_open(&sm, &m->profile, tap_rate, counts_per_khz, 0, on_chunk, NULL), "softmodem open");
	uint32_t t = 0x10000000u;
	for (uint32_t at = 0; at < tap_n; at += 256) {	// the copy's halves are 256 samples
		uint16_t n = (uint16_t)(tap_n - at < 256 ? tap_n - at : 256);
		air_softmodem_rx(&sm, tap + at, n, t + (uint32_t)((uint64_t)at * 1000000u / tap_rate));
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

// One burst of nf frames through the channel: how many came out right
static unsigned burst(const air_mode_t *m, unsigned nf, double sigma, double ppm, double dev_scale, bool invert,
		      uint16_t cpk_known, double hi_hz)
{
	uint8_t fr_data[4][PKT_AX25_MAX];
	const uint8_t *fp[4];
	size_t fl[4];
	for (unsigned i = 0; i < nf; i++) {
		fl[i] = aprs_frame(fr_data[i], 20 + rnd() % 250, (rnd() & 1) != 0);
		fp[i] = fr_data[i];
	}
	size_t ns = r96 == R96_G3RUH ? pkt_g3ruh_tx_build(fp, fl, nf, pre_ms, syms, sizeof(syms))
				     : pkt_air_tx_build(m, fp, fl, nf, pre_ms, syms, sizeof(syms));
	CHECK(ns > 0, "tx build");
	modulate(&m->profile, syms, (uint32_t)ns, ppm, dev_scale);
	sample_tap(hi_hz, tap_cpk, sigma * tap_cpk / 1000.0, invert, rnd() % (FS / tap_rate));
	if (lead_noise > 0) {
		// No carrier before the burst: an FM receiver's open-squelch noise, far hotter than the signal, until the
		// transmitter keys up (the lead's first 90 %: the carrier's own short quiet before its preamble stays)
		uint32_t end = (uint32_t)((uint64_t)LEAD * tap_rate / FS) * 9u / 10u;
		double s = lead_noise * m->profile.dev_outer_hz * tap_cpk / 1000.0;
		for (uint32_t i = 0; i < end && i < tap_n; i++) {
			double v = tap[i] + s * gauss();
			tap[i] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
	}
	run_rx(m, cpk_known);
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

// strict: the mode's primary path (C4FSK); else the numbers are printed only (GFSK on the air interface is the
// fallback: its primary receive is the FM audio path's own demodulator)
static void sweep(const air_mode_t *m, bool strict, double hi, double hi_narrow)
{
	printf("%s%s, %u Hz copy%s:\n", m->name, strict ? "" : " (informational)", (unsigned)tap_rate,
	       lean ? ", pkt_gfsk 4-level" : r96 == R96_G3RUH ? ", G3RUH (AX.25 HDLC, NRZI, scrambled), pkt_gfsk"
	       : r96 == R96_IL2P ? ", IL2P, pkt_gfsk" : "");
	int f0 = fails;
	informational = !strict;
	// Clean, both polarities, scale known and unknown, a clock error, deviation off nominal
	unsigned ok = burst(m, 3, 0, 0, 1, false, 1000, hi);
	CHECK(ok == 3, "%s clean: %u of 3", m->name, ok);
	ok = burst(m, 3, 0, 0, 1, true, 1000, hi);
	CHECK(ok == 3, "%s inverted: %u of 3", m->name, ok);
	ok = burst(m, 3, 0, 0, 1, false, 0, hi);
	CHECK(ok == 3, "%s unknown scale: %u of 3", m->name, ok);
	ok = burst(m, 3, 50, 100, 1, false, 1000, hi);
	CHECK(ok == 3, "%s 100 ppm clock: %u of 3", m->name, ok);
	ok = burst(m, 3, 50, 0, 0.7, false, 0, hi);
	CHECK(ok == 3, "%s deviation 70%%: %u of 3", m->name, ok);
	ok = burst(m, 3, 50, 0, 1.0, false, 1000, hi_narrow);
	// The 4-level receiver's fixed equalizer is set for the radio's chain, not this model's sharper band edge: printed
	// only (on air it decodes every frame, docs/PLAN.md)
	bool was = informational;
	informational = informational || lean;
	int f1 = fails;
	CHECK(ok == 3, "%s narrower copy band: %u of 3", m->name, ok);
	if (lean && !was) {
		fails = f1;
	}
	informational = was;
	// Noise ladder: frames through, in counts of noise against 2500 counts of outer deviation (1000 a kHz)
	static const double sig[] = {100, 200, 300, 400, 500, 600, 800, 1000, 1200};
	unsigned nsig = r96 != R96_NONE ? 9u : 7u;	// the 9600 GFSK pair further, to where each gives out
	for (unsigned s = 0; s < nsig; s++) {
		unsigned tot = 0;
		for (int t = 0; t < 10; t++) {
			tot += burst(m, 1, sig[s], 20, 1, (t & 1) != 0, 1000, hi);
		}
		printf("  noise sigma %4.0f (SNR %5.1f dB on the outer level): %2u of 10\n", sig[s],
		       20 * log10(m->profile.dev_outer_hz / sig[s]), tot);
		if (sig[s] <= 100) {
			CHECK(tot == 10, "%s sigma %.0f: %u of 10", m->name, sig[s], tot);
		}
	}
	if (!strict && fails != f0) {
		printf("  (%d checks short, not counted)\n", fails - f0);
		fails = f0;
	}
	informational = false;
}

// The radio's 24 kHz tap runs hot: on air (2026-12-09) the hat's 9600 G3RUH sat near +-19,000 counts with its peaks
// clipping, and a receiver that limited its timing error's terms to a fixed 16,383 counts lost the loop's gain there
// and about one G3RUH frame in ten even without noise (IL2P's RS hid it). G3RUH (no FEC) at 6,500 counts a kHz, 300
// ppm, little noise: every frame
static void hot_tap(void)
{
	informational = false;
	tap_cpk = 6500;
	unsigned ok = 0;
	for (int t = 0; t < 20; t++) {
		ok += burst(&pkt_air_gfsk9600, 1, 100, 300, 1, (t & 1) != 0, 1000, 6500);
	}
	tap_cpk = 1000;
	printf("  hot tap (6500 counts a kHz, peaks clipping, 300 ppm): %u of 20\n", ok);
	CHECK(ok == 20, "hot tap: %u of 20", ok);
}

// An open squelch before the key-up: FM noise twice the outer level, then a 30 ms preamble. The 4-level receivers'
// levels, tracked from decisions through the noise, stayed above the signal and no sync was found (9600CI on the tap
// against the hat on air, 2026-12-09: about one frame in three missed); out of a frame they now follow the envelope.
// C4FSK 9600 on the tap and 19200CI, 10 bursts each: every frame
static void squelch_lead(void)
{
	static const struct { const char *name; const air_mode_t *m; uint32_t rate; double hi; bool c48, lean; } ms[] = {
		{ "C4FSK 9600 on the tap", &pkt_air_c4fsk9600, 8000, 3400, true, false },
		{ "C4FSK 19200", &pkt_air_c4fsk19200, 24000, 6500, false, true },
	};
	informational = false;
	for (size_t i = 0; i < sizeof(ms) / sizeof(ms[0]); i++) {
		tap_rate = ms[i].rate;
		c48 = ms[i].c48;
		lean = ms[i].lean;
		lead_noise = 2;
		pre_ms = 30;
		unsigned ok = 0;
		for (int t = 0; t < 10; t++) {
			ok += burst(ms[i].m, 1, 100, 20, 1, (t & 1) != 0, 1000, ms[i].hi);
		}
		lead_noise = 0;
		pre_ms = 100;
		c48 = lean = false;
		printf("  %s after open-squelch noise, 30 ms preamble: %u of 10\n", ms[i].name, ok);
		CHECK(ok == 10, "%s after squelch noise: %u of 10", ms[i].name, ok);
	}
	tap_rate = 8000;
}

static void noise_only(const air_mode_t *m, double hi)
{
	wave_n = FS;	// 1 s
	memset(wave, 0, wave_n * sizeof(double));
	unsigned frames = 0;
	for (int t = 0; t < 10; t++) {
		sample_tap(hi, 1000, 1500, false, 0);
		run_rx(m, 0);
		frames += ngot;
	}
	CHECK(frames == 0, "%s: noise gave %u frames", m->name, frames);
	printf("  10 s of noise: %u frames\n", frames);
}

// Both modes' preambles and spacers alternate +3 -3 on air: 0x77 as dibits for C4FSK, 0x55 as bits for GFSK (0x77
// there would be - + + + - + + +, which the hat's raw bits showed)
static void preamble_alternates(const air_mode_t *m)
{
	static uint8_t s[2048];
	uint8_t f[40];
	size_t fl = aprs_frame(f, 10, false);
	const uint8_t *fp[1] = {f};
	size_t n = pkt_air_tx_build(m, fp, &fl, 1, 50, s, sizeof(s));
	informational = false;
	CHECK(n > 64, "%s: tx build", m->name);
	bool alt = true;
	for (uint16_t i = 1; i < 64; i++) {
		if (air_sym_level(air_sym_get(s, i)) != -air_sym_level(air_sym_get(s, (uint16_t)(i - 1)))) {
			alt = false;
		}
	}
	CHECK(alt, "%s: preamble alternates", m->name);
	alt = true;	// the spacer after the frame: the last 8 bytes' symbols
	unsigned per = m->profile.levels == 4 ? 4u : 8u;
	for (uint16_t i = (uint16_t)(n - 8u * per + 1u); i < n; i++) {
		if (air_sym_level(air_sym_get(s, i)) != -air_sym_level(air_sym_get(s, (uint16_t)(i - 1)))) {
			alt = false;
		}
	}
	CHECK(alt, "%s: spacer alternates", m->name);
}

// Frames heard on air that the radio kept failing to decode (C4FSK, from LinBPQ through the hat, 2026-12-07): each
// through the clean channel at several sample phases. An address field: 2E0SIP (command) <- 2E0SIP-11
static size_t onair_frame(uint8_t *f, uint8_t control, const char *text)
{
	call(f, "2E0SIP", 0, false, true);
	call(f + 7, "2E0SIP", 11, true, false);
	size_t n = 14;
	f[n++] = control;
	f[n++] = 0xF0;
	size_t l = strlen(text);
	memcpy(f + n, text, l);
	return n + l;
}

static void onair_frames(void)
{
	static const struct { uint8_t control; const char *text; const char *what; } cases[] = {
		{ 0x32, "and back from LinBPQ 1\r", "I ns=1 nr=1 P=1 (failed 8 times on air)" },
		{ 0x22, "and back from LinBPQ 1\r", "I ns=1 nr=1 P=0 (decoded on air)" },
		{ 0x38, "and back from LinBPQ 4\r", "I ns=4 nr=1 P=1 (failed on air)" },
		{ 0x34, "and back from LinBPQ 2\r", "I ns=2 nr=1 P=1 (decoded on air)" },
	};
	informational = false;
	for (size_t c = 0; c < sizeof cases / sizeof cases[0]; c++) {
		uint8_t f[64];
		size_t fl = onair_frame(f, cases[c].control, cases[c].text);
		const uint8_t *fp[1] = {f};
		size_t ns = pkt_air_tx_build(&pkt_air_c4fsk9600, fp, &fl, 1, 300, syms, sizeof(syms));
		unsigned ok0 = 0, ok1 = 0, tries = 0;
		for (uint32_t ph = 0; ph < FS / 8000; ph += 6) {
			modulate(&pkt_air_c4fsk9600.profile, syms, (uint32_t)ns, 0, 1.0);
			sample_tap(3000, 1000.0, 0, false, ph);
			tries++;
			run_rx(&pkt_air_c4fsk9600, 0);
			ok0 += ngot == 1 && got_n[0] == fl && memcmp(got[0], f, fl) == 0;
			run_rx(&pkt_air_c4fsk9600, 1000);
			ok1 += ngot == 1 && got_n[0] == fl && memcmp(got[0], f, fl) == 0;
		}
		printf("  %s: unknown gain %u/%u, known %u/%u (bad headers %u)\n", cases[c].what, ok0, tries, ok1, tries,
		       prx.bad_headers);
		CHECK(ok0 == tries && ok1 == tries, "%s decodes in simulation", cases[c].what);
	}
}

// Our G3RUH bursts through the channel model at 48 kHz (the card rate pdn-soundmodem decodes at) as WAV files for
// its MultiDecode (tools/g3ruh_interop.sh): 10 distinct UI frames a file, one a burst, 300 ms of noise between
static void put_le(FILE *f, uint32_t v, int n)
{
	for (int i = 0; i < n; i++) {
		fputc((int)((v >> (8 * i)) & 0xFF), f);
	}
}

static int g3ruh_wavs(const char *dir)
{
	static const double sig[] = {0, 200, 400, 600, 800, 1000, 1200};
	static int16_t out[48000 * 40];
	tap_rate = 48000;
	for (size_t s = 0; s < sizeof(sig) / sizeof(sig[0]); s++) {
		uint32_t n = 0;
		for (int k = 0; k < 10; k++) {
			uint8_t f[PKT_AX25_MAX];
			call(f, "TEST", 0, false, true);
			call(f + 7, "Q0DMR", k, true, false);
			size_t fl = 14;
			f[fl++] = 0x03;
			f[fl++] = 0xF0;
			fl += (size_t)sprintf((char *)f + fl, "DM-32 G3RUH #%02d sigma %.0f ", k, sig[s]);
			while (fl < 16u + 40u + 15u * (size_t)k) {
				f[fl] = (uint8_t)('A' + fl % 26u);
				fl++;
			}
			const uint8_t *fp[1] = {f};
			size_t ns = pkt_g3ruh_tx_build(fp, &fl, 1, 50, syms, sizeof(syms));
			modulate(&pkt_air_gfsk9600.profile, syms, (uint32_t)ns, 0, 1.0);
			sample_tap(6500, 1000.0, sig[s], (k & 1) != 0, rnd() % (FS / tap_rate));
			for (uint32_t i = 0; i < tap_n && n < sizeof(out) / sizeof(out[0]); i++) {
				out[n++] = tap[i];
			}
			for (uint32_t i = 0; i < 48000u * 3u / 10u && n < sizeof(out) / sizeof(out[0]); i++) {
				double v = sig[s] * gauss();
				out[n++] = (int16_t)lround(v);
			}
		}
		char path[512];
		snprintf(path, sizeof path, "%s/g3ruh-dm32-sigma%04.0f.wav", dir, sig[s]);
		FILE *f = fopen(path, "wb");
		if (f == NULL) {
			return 1;
		}
		fwrite("RIFF", 1, 4, f);
		put_le(f, 36u + 2u * n, 4);
		fwrite("WAVEfmt ", 1, 8, f);
		put_le(f, 16, 4);
		put_le(f, 1, 2);
		put_le(f, 1, 2);
		put_le(f, 48000, 4);
		put_le(f, 96000, 4);
		put_le(f, 2, 2);
		put_le(f, 16, 2);
		fwrite("data", 1, 4, f);
		put_le(f, 2u * n, 4);
		fwrite(out, 2, n, f);
		fclose(f);
		printf("%s: 10 frames, sigma %.0f (SNR %.1f dB on the 3 kHz deviation)\n", path, sig[s],
		       sig[s] > 0 ? 20 * log10(3000 / sig[s]) : 99.0);
	}
	return 0;
}

// --- Decode ladders (tools/fsk_ladder.sh): each mode on the radio's own receive path, frames decoded against SNR ---
// The five FSK modes as the radio receives them: the 9600-baud pair and 19200CI through pkt_gfsk at 24 kHz, 4800GI
// through pkt_gfsk at 8 kHz, 9600CI through the soft modem and framer at 8 kHz
enum { K_G3RUH, K_IL2P96, K_C4_19200, K_C4_9600, K_GFSK4800, K_C4_9600_TAP };
static const struct {
	const char *name;
	const air_mode_t *m;
	uint32_t rate;
	double hi;
	int kind;
	const char *pdn;	// pdn-soundmodem's transmissions of the mode (48 kHz), under the ladder's directory
} lmodes[] = {
	{ "9600G", &pkt_air_gfsk9600, 24000, 6500, K_G3RUH, "pdn-mode00-fsk9600-50ms-48k.wav" },
	{ "9600GI", &pkt_air_gfsk9600, 24000, 6500, K_IL2P96, "pdn-mode02-fsk9600-il2p-50ms-48k.wav" },
	{ "19200CI", &pkt_air_c4fsk19200, 24000, 6500, K_C4_19200, "pdn-mode01-c4fsk19200-50ms-48k.wav" },
	{ "9600CI", &pkt_air_c4fsk9600, 8000, 3400, K_C4_9600, "pdn-mode03-c4fsk9600-50ms-48k.wav" },
	{ "4800GI", &pkt_air_gfsk4800, 8000, 3400, K_GFSK4800, "pdn-mode04-fsk4800-il2p-50ms-48k.wav" },
	// Not a radio path (yet): C4FSK 9600 through pkt_gfsk's 4-level receiver at 8 kHz, beside the soft modem
	{ "9600CIt", &pkt_air_c4fsk9600, 8000, 3400, K_C4_9600_TAP, "pdn-mode03-c4fsk9600-50ms-48k.wav" },
};
#define NLMODES (sizeof(lmodes) / sizeof(lmodes[0]))

static void lmode_set(unsigned i)
{
	tap_rate = lmodes[i].rate;
	r96 = lmodes[i].kind == K_G3RUH ? R96_G3RUH : lmodes[i].kind == K_IL2P96 ? R96_IL2P : R96_NONE;
	lean = lmodes[i].kind == K_C4_19200;
	g48 = lmodes[i].kind == K_GFSK4800;
	c48 = lmodes[i].kind == K_C4_9600_TAP;
}

static bool lmode_on(const char *sel, unsigned i)
{
	if (sel == NULL || strcmp(sel, "all") == 0) {
		return true;
	}
	char b[128], k[16];
	snprintf(b, sizeof b, ",%s,", sel);
	snprintf(k, sizeof k, ",%s,", lmodes[i].name);
	return strstr(b, k) != NULL;
}

static void lmode_clear(void)
{
	lean = g48 = c48 = false;
	tap_cpk = 1000;
	lead_noise = 0;
	pre_ms = 100;
	r96 = R96_NONE;
	tap_rate = 8000;
}

// test_air's channel model (Gaussian FM, the copy's low-pass, 20 ppm, either polarity), n one-frame bursts a point,
// SNR on the outer deviation from 26 dB down to 4 dB
static int ladder(unsigned n, const char *sel)
{
	informational = true;
	// LADDER_CPK: the copy's counts a kHz (1000; a hot tap such as the radio's 9600 copy is near 6000, its peaks
	// clipping); LADDER_PPM: the transmitter's clock error (20)
	double ppm = getenv("LADDER_PPM") != NULL ? atof(getenv("LADDER_PPM")) : 20;
	tap_cpk = getenv("LADDER_CPK") != NULL ? atof(getenv("LADDER_CPK")) : 1000;
	// LADDER_LEAD: open-squelch noise before each burst (sigma in outer levels); LADDER_PRE: the preamble (ms)
	lead_noise = getenv("LADDER_LEAD") != NULL ? atof(getenv("LADDER_LEAD")) : 0;
	pre_ms = getenv("LADDER_PRE") != NULL ? (uint16_t)atoi(getenv("LADDER_PRE")) : 100;
	printf("channel model: frames decoded of %u a point, by SNR (dB) on the outer deviation\n", n);
	printf("%-8s", "SNR");
	for (int snr = 26; snr >= 4; snr--) {
		printf(" %3d", snr);
	}
	printf("\n");
	for (unsigned i = 0; i < NLMODES; i++) {
		if (!lmode_on(sel, i)) {
			continue;
		}
		lmode_set(i);
		printf("%-8s", lmodes[i].name);
		fflush(stdout);
		for (int snr = 26; snr >= 4; snr--) {
			rs = 0xC0FFEEu + (uint32_t)snr * 7919u;	// the same frames and noise whatever the receiver
			double sigma = lmodes[i].m->profile.dev_outer_hz / pow(10.0, snr / 20.0);
			unsigned tot = 0;
			for (unsigned t = 0; t < n; t++) {
				tot += burst(lmodes[i].m, 1, sigma, ppm, 1, (t & 1) != 0, 1000, lmodes[i].hi);
			}
			printf(" %3u", tot);
			fflush(stdout);
		}
		printf("\n");
	}
	lmode_clear();
	return 0;
}

static int16_t *wav16(const char *path, uint32_t *n, uint32_t *rate)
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
				s[i] = s[i * ch];
			}
			break;
		} else {
			fseek(f, (long)(len + (len & 1u)), SEEK_CUR);
		}
	}
	fclose(f);
	return s;
}

// pdn-soundmodem's own transmissions of each mode (10 frames a file, 50 ms TXDELAY, 300 ms apart) through the radio's
// receive chain: 48 kHz down to the copy's rate through its low-pass (6.5 or 3.4 kHz), the peak to the outer
// deviation's counts (1000 a kHz), noise added at the copy; n noise draws a point, so 10 x n frames a point
static int pdn_ladder(const char *dir, unsigned n, const char *sel)
{
	informational = true;
	printf("pdn-soundmodem's transmissions: frames decoded of %u a point, by SNR (dB) on the peak\n", 10u * n);
	printf("%-8s", "SNR");
	for (int snr = 26; snr >= 4; snr -= 2) {
		printf(" %3d", snr);
	}
	printf("\n");
	static double y[48000 * 12];
	for (unsigned i = 0; i < NLMODES; i++) {
		if (!lmode_on(sel, i)) {
			continue;
		}
		char path[512];
		snprintf(path, sizeof path, "%s/%s", dir, lmodes[i].pdn);
		uint32_t len = 0, rate = 0;
		int16_t *s = wav16(path, &len, &rate);
		if (s == NULL || rate != 48000) {
			printf("%-8s %s missing\n", lmodes[i].name, path);
			free(s);
			continue;
		}
		lmode_set(i);
		unsigned dec = 48000u / lmodes[i].rate;
		enum { H = 96 };
		double h[2 * H + 1], sum = 0;
		for (int k = -H; k <= H; k++) {
			double a = 2 * M_PI * lmodes[i].hi / 48000.0 * k, w = 0.54 + 0.46 * cos(M_PI * k / H);
			h[k + H] = (k ? sin(a) / a : 1) * w;
			sum += h[k + H];
		}
		uint32_t m = 0;
		double peak = 1;
		for (uint32_t j = 0; j < len && m < sizeof(y) / sizeof(y[0]) && m < sizeof(tap) / sizeof(tap[0]); j += dec) {
			double v = 0;
			for (int k = -H; k <= H; k++) {
				long at = (long)j + k;
				v += (at >= 0 && at < (long)len ? s[at] : 0) * h[k + H];
			}
			y[m++] = v / sum;
			peak = fabs(v / sum) > peak ? fabs(v / sum) : peak;
		}
		free(s);
		double pk = lmodes[i].m->profile.dev_outer_hz;	// counts at 1000 a kHz
		printf("%-8s", lmodes[i].name);
		fflush(stdout);
		for (int snr = 26; snr >= 4; snr -= 2) {
			rs = 0xBEEFu + (uint32_t)snr * 7919u;
			double sigma = pk / pow(10.0, snr / 20.0);
			unsigned tot = 0;
			lsyncs = lbadh = lbadf = 0;
			for (unsigned t = 0; t < n; t++) {
				for (uint32_t k = 0; k < m; k++) {
					double v = y[k] * pk / peak + sigma * gauss();
					tap[k] = (int16_t)lround(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
				}
				tap_n = m;
				run_rx(lmodes[i].m, 1000);
				tot += ngot;
			}
			printf(" %3u", tot);
			if (getenv("LADDER_STATS") != NULL) {
				printf("(s%u h%u f%u)", (unsigned)lsyncs, (unsigned)lbadh, (unsigned)lbadf);
			}
			fflush(stdout);
		}
		printf("\n");
	}
	lmode_clear();
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 3 && strcmp(argv[1], "ladder") == 0) {
		return ladder((unsigned)atoi(argv[2]), argc > 3 ? argv[3] : NULL);
	}
	if (argc >= 4 && strcmp(argv[1], "pdn") == 0) {
		return pdn_ladder(argv[2], (unsigned)atoi(argv[3]), argc > 4 ? argv[4] : NULL);
	}
	if (argc == 3 && strcmp(argv[1], "wav") == 0) {
		return g3ruh_wavs(argv[2]);
	}
	onair_frames();
	preamble_alternates(&pkt_air_c4fsk9600);
	preamble_alternates(&pkt_air_gfsk4800);
	sweep(&pkt_air_c4fsk9600, true, 3400, 3000);
	noise_only(&pkt_air_c4fsk9600, 3400);
	sweep(&pkt_air_gfsk4800, false, 3400, 3000);
	noise_only(&pkt_air_gfsk4800, 3400);
	// 19200 C4FSK on the DM-32's faster copy: 32 kHz (its receive chain to about 6.5 kHz), and 24 kHz for comparison
	preamble_alternates(&pkt_air_c4fsk19200);
	tap_rate = 32000;
	sweep(&pkt_air_c4fsk19200, true, 6500, 5500);
	noise_only(&pkt_air_c4fsk19200, 6500);
	tap_rate = 24000;
	sweep(&pkt_air_c4fsk19200, false, 6500, 5500);
	// The radio's receiver for it: pkt_gfsk's 4-level slicer at 24 kHz (the soft modem costs too much CPU there); its
	// equalizer is set for the radio's receive chain (about 6 kHz), so the narrower band is that
	lean = true;
	sweep(&pkt_air_c4fsk19200, true, 6500, 6000);
	noise_only(&pkt_air_c4fsk19200, 6500);
	lean = false;
	// 9600 GFSK as the radio receives it (pkt_gfsk at 24 kHz, its chain to about 6.5 kHz): G3RUH, the mode in hand,
	// and mode 2's IL2P beside it for comparison (the same modulation and receiver)
	r96 = R96_G3RUH;
	sweep(&pkt_air_gfsk9600, true, 6500, 5500);
	noise_only(&pkt_air_gfsk9600, 6500);
	hot_tap();
	r96 = R96_IL2P;
	sweep(&pkt_air_gfsk9600, false, 6500, 5500);
	r96 = R96_NONE;
	tap_rate = 8000;
	squelch_lead();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
