// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// GFSK 4800 on the FM audio path (pkt_gfsk.h)
#include "pkt_gfsk.h"

#include <string.h>

#include "pkt_tables.h"

// The per-sample path runs from SRAM on the C-SKY radios (flash fetches cost more than the arithmetic there)
#if defined(__csky__)
#define PKT_HOT	__attribute__((section(".ramfunc"), noinline))
#else
#define PKT_HOT
#endif

#define POS_STEP	192	// one 8 kHz sample in 1/GFSK_RES symbol: 320 x 4800 / 8000
#define HALF		(GFSK_SPAN * GFSK_RES / 2)

void pkt_gfsk_tx_start(pkt_gfsk_tx_t *t, const uint8_t *bytes, size_t nbytes, int16_t amp)
{
	t->bytes = bytes;
	t->nbits = (uint32_t)nbytes * 8u;
	t->n = 0;
	t->total = (t->nbits * GFSK_RES + HALF) / POS_STEP + 1u;
	t->amp = amp;
}

static inline int bit_level(const pkt_gfsk_tx_t *t, int32_t k)
{
	if (k < 0 || (uint32_t)k >= t->nbits) {
		return 0;
	}
	return (t->bytes[k >> 3] >> (7 - (k & 7))) & 1 ? 1 : -1;
}

size_t pkt_gfsk_tx_pcm(pkt_gfsk_tx_t *t, int16_t *out, size_t max)
{
	size_t w = 0;
	while (w < max && t->n < t->total) {
		int32_t p = (int32_t)(t->n * POS_STEP);	// this sample's place, symbol k's centre at k * GFSK_RES
		int32_t k0 = (p - HALF + GFSK_RES - 1) / GFSK_RES;
		if (p - HALF + GFSK_RES - 1 < 0) {
			k0 = 0;
		}
		int32_t acc = 0;
		for (int32_t k = k0; k * GFSK_RES < p + HALF; k++) {
			int32_t idx = p - k * GFSK_RES + HALF;
			if (idx >= 0 && idx < GFSK_SPAN * GFSK_RES) {
				acc += bit_level(t, k) * gfsk_pulse[idx];
			}
		}
		out[w++] = (int16_t)((acc * t->amp) >> 14);
		t->n++;
	}
	return w;
}

// Receive (docs/FSK-RX-CPU.md): the low-pass evaluated only at the instants wanted, each symbol's and, where the
// symbol differs from the one before, the instant half a symbol earlier; timing from Gardner's detector on those two,
// as pkt_qpsk does (its matched filter at Gardner's two instants a symbol). The 10-points-a-symbol interpolator and
// Dire Wolf style DPLL this replaces filtered every point and sliced it, for a zero crossing at a tenth of a symbol.
#define T_ONE		65536	// an input sample in the timing's units
#if LPF_PH == 16
#define PH_SHIFT	12
#elif LPF_PH == 8
#define PH_SHIFT	13
#else
#error "LPF_PH: 8 or 16"
#endif
_Static_assert(PKT_GFSK_PH == LPF_PH, "pkt_gfsk.h's copy of the table's instants");
// The timing error's scale: (y[k - 1/2] - mid) (y[k - 1] - y[k]) over the amplitude squared (Q12) comes to about 4
// x the instant's offset in symbols at a lone transition (the filtered crossing's slope about 2 amplitudes a symbol).
// The loop's gains: the share of that offset taken out at each transition, Q8: hunting quick enough to lock inside a
// short preamble (as the DPLL's 0.67 inertia did), in a frame steadier (half the DPLL's 0.89 share: the channel model
// and pdn-soundmodem's files a little better, 100 ppm still followed). The envelope trackers' attack at the symbol
// instants, a shift: 1/8 a symbol (1/2, nearer the 10-point trackers' rate, followed a clean signal's overshoots and
// lost G3RUH frames on pdn's files)
#define TE_SYM		16384	// Q12 error at a symbol's offset
#ifndef PKT_GFSK_G_HUNT
#define PKT_GFSK_G_HUNT	85	// 0.33
#endif
#ifndef PKT_GFSK_G_LOCK
#define PKT_GFSK_G_LOCK	14	// 0.055
#endif
#ifndef PKT_GFSK_ENV_ATT
#define PKT_GFSK_ENV_ATT	3
#endif
// The 4-level modes' low-pass and the equalizer's start (each neighbour's share taken out, 1/256). The adaptive
// equalizer takes up the ISI, so the low-pass can cut noise harder than the fixed 3-tap one allowed (19200CI had an
// 8 kHz cut and 24/256; 4800 symbols/s no filter past the copy's): 6.5 kHz for 9600 symbols/s, 3.2 kHz for 4800,
// both from no ISI taken out (docs/ADAPTIVE-EQ.md)
#ifndef C4_ISI
#define C4_ISI		0
#endif
#ifndef C4_ISI_4800
#define C4_ISI_4800	0
#endif
#ifndef C4_HUNT_DECAY
#define C4_HUNT_DECAY	7	// 1/128 a symbol (1/32 sagged on the preamble, 1/256 not gone after a short one)
#endif
#ifndef C4_19200_LPF
#define C4_19200_LPF	lpf24pw
#endif
#ifndef C4_4800_LPF
#define C4_4800_LPF	lpf8pw
#endif

// The 4-level equalizer: EQ_N taps on the symbol samples, the decision EQ_D symbols late, from a start of each
// neighbour's share `isi` (1/256) taken out; adaptive with LMS steps of 2^-mu in a frame (mu 0: fixed)
#define EQ_N		PKT_GFSK_EQ_TAPS
#define EQ_D		(EQ_N / 2u)
#ifndef PKT_GFSK_EQ_WMAX
#define PKT_GFSK_EQ_WMAX	8192	// Q14: half
#endif
#define EQ_WMAX		PKT_GFSK_EQ_WMAX
#define EQ_RING		32	// symbol samples kept: the sync and the taps' span
#ifndef PKT_GFSK_EQ_SYNC_PASSES
#define PKT_GFSK_EQ_SYNC_PASSES	3
#endif
#define EQ_SYNC_PASSES	PKT_GFSK_EQ_SYNC_PASSES
#ifndef PKT_GFSK_EQ_SYNC_MU
#define PKT_GFSK_EQ_SYNC_MU	4
#endif
#define EQ_SYNC_MU	PKT_GFSK_EQ_SYNC_MU
#ifndef PKT_GFSK_EQ_LEAK
#define PKT_GFSK_EQ_LEAK	9	// out of a frame, the taps 2^-9 of the way back to their start a symbol
#endif
#define EQ_LEAK		PKT_GFSK_EQ_LEAK
#ifndef PKT_GFSK_EQ_MU
#define PKT_GFSK_EQ_MU	6	// C4FSK 9600
#endif
#ifndef PKT_GFSK_EQ_MU19
#define PKT_GFSK_EQ_MU19	6	// C4FSK 19200
#endif
static inline int32_t clamp16(int32_t v)
{
	return v > 16383 ? 16383 : v < -16383 ? -16383 : v;
}

// x (input counts) in amplitudes, Q12: limited to four amplitudes first, so the product with ia (2^20 / the
// amplitude) stays within 2^22 whatever the level. A copy near full scale has amplitudes past 16383 counts: limiting
// x to a fixed 16383 instead (as before) cut the timing loop's gain to under half on a hot tap and lost G3RUH frames
// on air (docs/FSK-RX-CPU.md)
static inline int32_t norm_a(const pkt_gfsk_rx_t *r, int32_t x)
{
	int32_t l = 4 * r->ac;
	x = x > l ? l : x < -l ? -l : x;
	return clamp16((x * r->ia) >> 8);
}

// d / 2^s rounded toward zero both ways (below)
static inline int32_t toward(int32_t d, unsigned s);

static void eq_init(pkt_gfsk_rx_t *r, int isi, unsigned mu)
{
	memset(r->ew, 0, sizeof(r->ew));
	r->ew[EQ_D - 1u] = r->ew[EQ_D + 1u] = r->ew0 = -isi * 64;
	r->eq_mu = (uint8_t)mu;
}

// The equalizer's inputs for the symbol `back` + EQ_D symbols before the newest: the EQ_N samples around it from
// the middle, input counts, the newest first
static inline void eq_x(const pkt_gfsk_rx_t *r, unsigned back, int32_t mid, int32_t *xs)
{
	int32_t m = mid >> 8;
	for (unsigned j = 0; j < EQ_N; j++) {
		xs[j] = r->hs[(r->hi_at - back - j) & (EQ_RING - 1u)] - m;
	}
}

// A sync just taken: the taps taught on its 16 known symbols (all outer, not alternating: what the preamble can't
// show them) before the header that follows is decided, the outer levels with them. Passes over the sync, oldest
// symbol first, with the known levels as the targets (data-aided LMS); an inverted channel's sync is upside down
static __attribute__((noinline)) void eq_sync_train(pkt_gfsk_rx_t *r, int32_t mid)
{
	bool inv = r->il2p.inv != 0u;
	for (unsigned p = 0; p < EQ_SYNC_PASSES; p++) {
		for (unsigned i = 0; i < 16u; i++) {
			bool up = ((PKT_C4FSK_SYNC_WORD >> (30u - 2u * i)) & 3u) == 1u;	// 01 +3, 11 -3
			int32_t *lv = &r->lv[up != inv ? 0 : 3];
			int32_t xs[EQ_N];
			eq_x(r, 15u - i, mid, xs);
			int32_t eq = mid + xs[EQ_D] * 256;
			for (unsigned j = 0; j < EQ_N; j++) {
				if (j != EQ_D) {
					eq += (r->ew[j] * xs[j]) >> 6;
				}
			}
			int32_t en = norm_a(r, (*lv - eq) >> 8);
			for (unsigned j = 0; j < EQ_N; j++) {
				if (j != EQ_D) {
					int32_t w = r->ew[j] + ((en * norm_a(r, xs[j])) >> (10u + EQ_SYNC_MU));
					r->ew[j] = w > EQ_WMAX ? EQ_WMAX : w < -EQ_WMAX ? -EQ_WMAX : w;
				}
			}
			*lv += toward(eq - *lv, 3);
		}
	}
}

// The table (LPF_PH instants a sample, each instant's taps in a row, newest sample's first) into the receiver's copy,
// each instant's taps reversed: oldest sample's first (lpf_at)
static void load_lpf(pkt_gfsk_rx_t *r, const int16_t *t, unsigned taps)
{
	r->taps = (uint8_t)taps;
	for (unsigned p = 0; p < LPF_PH; p++) {
		for (unsigned j = 0; j < taps; j++) {
			r->lpf[p * taps + taps - 1u - j] = t[p * taps + j];
		}
	}
}

static void set_rate(pkt_gfsk_rx_t *r, uint32_t rate, uint32_t baud)
{
	r->sps = (int32_t)(((uint64_t)rate << 16) / baud);
	r->kh = (int32_t)((int64_t)r->sps * PKT_GFSK_G_HUNT / TE_SYM);	// (Q12 error x kh) >> 8: Q16 samples
	r->kl = (int32_t)((int64_t)r->sps * PKT_GFSK_G_LOCK / TE_SYM);
	r->t = r->sps;
	r->ia = 1 << 15;
	r->ac = 32;
}

bool pkt_gfsk_rx_init_baud(pkt_gfsk_rx_t *r, uint32_t baud, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	if (baud == PKT_GFSK_BAUD) {
		load_lpf(r, lpf8p, 8u);
		set_rate(r, PKT_GFSK_RATE, baud);
	} else if (baud == PKT_GFSK9600_BAUD) {
		load_lpf(r, lpf24p, 12u);
		set_rate(r, PKT_GFSK9600_RATE, baud);
	} else {
		return false;
	}
	r->levels = 2u;
	pkt_il2p_rx_init(&r->il2p, true, frame, ctx);
	return true;
}

void pkt_gfsk_rx_init_c4(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	(void)pkt_gfsk_rx_init_baud(r, PKT_GFSK9600_BAUD, frame, ctx);
	r->levels = 4u;
	eq_init(r, C4_ISI, PKT_GFSK_EQ_MU19);
	load_lpf(r, C4_19200_LPF, 12u);
	pkt_il2p_rx_sync(&r->il2p, PKT_C4FSK_SYNC_WORD, 32u, 0xAAu, 2u);	// 16 symbols: two bits wrong, as the hat
}

void pkt_gfsk_rx_init_c4_4800(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	(void)pkt_gfsk_rx_init_baud(r, PKT_GFSK_BAUD, frame, ctx);
	r->levels = 4u;
	eq_init(r, C4_ISI_4800, PKT_GFSK_EQ_MU);
	load_lpf(r, C4_4800_LPF, 8u);
	pkt_il2p_rx_sync(&r->il2p, PKT_C4FSK_SYNC_WORD, 32u, 0xAAu, 2u);
}

void pkt_gfsk_rx_init(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	(void)pkt_gfsk_rx_init_baud(r, PKT_GFSK_BAUD, frame, ctx);
}

// d / 2^s rounded toward zero both ways: an arithmetic shift floors, so the trackers' decay toward the signal (the
// high one steps down, the low one up) would move one by at least a count a sample and the other not at all, and a
// weak signal's midpoint would sit far off centre for most of a preamble (found in DM32EMU's two-radio test)
static inline int32_t toward(int32_t d, unsigned s)
{
	return d >= 0 ? d >> s : -((-d) >> s);
}

// The low-pass's output at instant `at` (Q16 samples after the newest; under one sample, and no more than a few
// before it), input counts
static PKT_HOT int32_t lpf_at(const pkt_gfsk_rx_t *r, int32_t at)
{
	unsigned back = (unsigned)(-(at >> 16));	// whole samples before the newest (at >> 16 floors)
	unsigned taps = r->taps;
	const int16_t *h = &r->x[((r->xi - back) & 15u) + 17u - taps];	// the oldest sample the taps weigh
	const int16_t *c = &r->lpf[(((uint32_t)at & 0xFFFFu) >> PH_SHIFT) * taps];
	// Written out, oldest first (the taps are kept in that order): GCC keeps a loop at -O2, eight instructions a tap
	// on the CK803S against four here (a negative offset costs an instruction of its own)
	int32_t acc = c[0] * h[0] + c[1] * h[1] + c[2] * h[2] + c[3] * h[3] + c[4] * h[4] + c[5] * h[5] + c[6] * h[6] +
		      c[7] * h[7];
	if (taps == 12u) {
		acc += c[8] * h[8] + c[9] * h[9] + c[10] * h[10] + c[11] * h[11];
	}
	return acc >> 15;
}


static PKT_HOT void symbol(pkt_gfsk_rx_t *r)
{
	int32_t y = lpf_at(r, r->t);
	int32_t vs = y * 256;	// x 256: room for the slow decay's steps at a weak signal (a few hundred counts)
	// The envelope from the symbol instants: up quickly, down slowly (as the 10-point trackers did over a symbol)
	// 4 levels while hunting decay quickly (C4_HUNT_DECAY): an open squelch's noise before a key-up is far hotter than
	// the signal, and at the 2-level rate the envelope still sat above the preamble when the sync came
	if (r->levels == 4u && !pkt_il2p_rx_busy(&r->il2p)) {
		r->hi += (vs > r->hi) ? toward(vs - r->hi, PKT_GFSK_ENV_ATT) : toward(vs - r->hi, C4_HUNT_DECAY);
		r->lo += (vs < r->lo) ? toward(vs - r->lo, PKT_GFSK_ENV_ATT) : toward(vs - r->lo, C4_HUNT_DECAY);
	} else {
		r->hi += (vs > r->hi) ? toward(vs - r->hi, PKT_GFSK_ENV_ATT) : toward((vs - r->hi) * 5, 11);
		r->lo += (vs < r->lo) ? toward(vs - r->lo, PKT_GFSK_ENV_ATT) : toward((vs - r->lo) * 5, 11);
	}
	int32_t mid = r->hi / 2 + r->lo / 2, amp = r->hi / 2 - r->lo / 2;
	if (r->levels == 4u && r->lv[0] != r->lv[3]) {
		mid = r->lv[1] / 2 + r->lv[2] / 2;	// the levels' own middle: an offset or a squashed side doesn't move it
		amp = r->lv[0] / 2 - r->lv[3] / 2;
	}
	bool b = vs > mid;
	int32_t yp = r->yp;
	r->yp = vs;
	r->bits++;
	if (r->levels == 4u) {
		// Each of the four levels tracked from the symbols decided as it, the thresholds halfway between: not the
		// envelope, whose peaks are runs of one outer level (ISI lifts them above a lone outer symbol), and a receive
		// copy that clips squashes one side. Started from the envelope (outer at its peaks), and an inner level kept
		// to a fifth to a half of its side's outer distance, so a preamble (all outer, a tone at half the symbol rate
		// that comes through well below the outer level) can't drag the inner ones with it
		int32_t *lv = r->lv;
		// Equalize and decide the symbol EQ_D before this one: its neighbours' shares taken out by the taps (the
		// centre tap fixed at one: the levels' tracking below holds the scale and offset, the taps only the ISI)
		r->hi_at = (uint8_t)((r->hi_at + 1u) & (EQ_RING - 1u));
		r->hs[r->hi_at] = (int16_t)(y > 32767 ? 32767 : y < -32767 ? -32767 : y);
		int32_t xs[EQ_N];	// the samples from the middle, input counts
		eq_x(r, 0u, mid, xs);
		int32_t eq = mid + xs[EQ_D] * 256;
		for (unsigned j = 0; j < EQ_N; j++) {
			if (j != EQ_D) {
				eq += (r->ew[j] * xs[j]) >> 6;	// Q14 taps x counts to x 256: under 2^28
			}
		}
		int32_t o = r->hi / 2 - r->lo / 2, me = r->hi / 2 + r->lo / 2;
		if (lv[0] == lv[3]) {
			lv[0] = me + o;
			lv[1] = me + o / 3;
			lv[2] = me - o / 3;
			lv[3] = me - o;
		} else if (!pkt_il2p_rx_busy(&r->il2p)) {
			// Out of a frame the outer levels are kept within the envelope (quick to fall while hunting, above):
			// after an open squelch's noise the levels tracked from decisions stayed above the signal, every outer
			// symbol read as an inner one (never pulling them down) and no sync was found (the hat's 9600CI on the
			// tap on air, 2026-12-09: about a frame in three missed). Setting them from the envelope outright lost
			// 1 dB on pdn-soundmodem's pulse
			lv[0] = lv[0] > me + o ? me + o : lv[0];
			lv[3] = lv[3] < me - o ? me - o : lv[3];
		}
		unsigned d = eq > mid ? (eq > lv[0] / 2 + lv[1] / 2 ? 0u : 1u) : (eq > lv[2] / 2 + lv[3] / 2 ? 2u : 3u);
		// Decision-directed LMS on the side taps, normalized by the amplitude (ia): the error from the decided level.
		// Only in a frame (after its sync): on noise between bursts the taps would walk anywhere, and on the
		// preamble (outer symbols alternating) only their sum is seen, which trades against the tracked outer level
		// and wanders. Out of a frame they drift back to their start, slowly (a key-up's next frame keeps them)
		unsigned mu = pkt_il2p_rx_busy(&r->il2p) ? r->eq_mu : 0u;
		if (mu != 0u) {
			int32_t en = norm_a(r, (lv[d] - eq) >> 8);
			for (unsigned j = 0; j < EQ_N; j++) {
				if (j != EQ_D) {
					int32_t w = r->ew[j] + ((en * norm_a(r, xs[j])) >> (10u + mu));
					r->ew[j] = w > EQ_WMAX ? EQ_WMAX : w < -EQ_WMAX ? -EQ_WMAX : w;
				}
			}
		} else if (r->eq_mu != 0u) {
			for (unsigned j = 0; j < EQ_N; j++) {
				int32_t w0 = j == EQ_D - 1u || j == EQ_D + 1u ? r->ew0 : 0;
				int32_t dw = w0 - r->ew[j];
				r->ew[j] += toward(dw, EQ_LEAK) + (dw > 0) - (dw < 0);	// at least a step: it does arrive
			}
		}
		lv[d] += toward(eq - lv[d], 4);
		int32_t c = lv[0] / 2 + lv[3] / 2, op = lv[0] - c, on = c - lv[3];
		if (op < 1 || on < 1) {
			lv[0] = lv[3] = 0;	// collapsed (silence): start again from the envelope
		} else {
			int32_t ip = lv[1] - c, in = c - lv[2];
			ip = ip > op / 2 ? op / 2 : ip < op / 5 ? op / 5 : ip;
			in = in > on / 2 ? on / 2 : in < on / 5 ? on / 5 : in;
			lv[1] = c + ip;
			lv[2] = c - in;
		}
#ifdef PKT_GFSK_DEBUG
		extern void pkt_gfsk_debug(int32_t vs, int32_t mid, int32_t third);
		pkt_gfsk_debug(eq, mid, (int32_t)d);
#endif
		bool busy = pkt_il2p_rx_busy(&r->il2p);
		pkt_il2p_rx_bit(&r->il2p, d >= 2u ? 1u : 0u);	// the sign: 0 above the middle (01, 00), 1 below (10, 11)
		pkt_il2p_rx_bit(&r->il2p, d == 0u || d == 3u ? 1u : 0u);	// outer: 01 +3, 11 -3; inner 00 +1, 10 -1
		if (!busy && pkt_il2p_rx_busy(&r->il2p) && r->eq_mu != 0u) {
			eq_sync_train(r, mid);
		}
	} else if (r->sink != NULL) {
		unsigned f = r->sink(r->sink_mem, b ? 1u : 0u);	// G3RUH: its flags are the preamble
		r->sink_busy = (f & PKT_GFSK_SINK_BUSY) != 0;
		r->pre_hits += (f & PKT_GFSK_SINK_PREAMBLE) != 0;
	} else {
		pkt_il2p_rx_bit(&r->il2p, b ? 1u : 0u);
	}
	// The alternating preamble, either sense, two bits wrong allowed in 32 (on noise about one in 2^27 bits); not
	// G3RUH's, whose scrambled flags look like data. Looked for every eighth symbol: a preamble is far longer
	r->pre_sh = (r->pre_sh << 1) | (b ? 1u : 0u);
	if (r->sink == NULL && (r->bits & 7u) == 0u) {
		uint32_t x0 = r->pre_sh ^ 0x55555555u, x1 = r->pre_sh ^ 0xAAAAAAAAu;
		int n0 = 0, n1 = 0;
		while (x0 && n0 <= 2) { x0 &= x0 - 1u; n0++; }
		while (x1 && n1 <= 2) { x1 &= x1 - 1u; n1++; }
		if (n0 <= 2 || n1 <= 2)
			r->pre_hits++;
	}

	// The amplitude's scale for the timing error, now and then (a division)
	if ((r->bits & 7u) == 0u) {
		int32_t a = amp >> 8;
		r->ac = a < 32 ? 32 : a > 32767 ? 32767 : a;
		r->ia = (1 << 20) / r->ac;
	}
	// Gardner (the instant half a symbol back sits on a move): positive when the instants are early. Skipped only
	// where the two symbol samples are within 1/16 of an amplitude of each other (a run: it says nothing there).
	// Gated at half an amplitude instead, as before, a clean alternating preamble sampled on its crossings (both
	// samples near the middle) never reached the loop, which stayed there: a capture's frames lost
	int32_t dy = (yp - vs) >> 8;
	if (dy > (amp >> 12) || -dy > (amp >> 12)) {
		int32_t ym = lpf_at(r, r->t - r->sps / 2) - (mid >> 8);
		// Both in amplitudes (Q12), their product Q12 of the amplitude squared: 32 bits throughout
		int32_t u = norm_a(r, ym), v = norm_a(r, dy);
		int32_t te = (u * v) >> 12;
		te = te > TE_SYM ? TE_SYM : te < -TE_SYM ? -TE_SYM : te;
		int32_t step = (te * (pkt_gfsk_rx_in_frame(r) ? r->kl : r->kh)) >> 8;
		r->t += step;
	}
	r->t += r->sps;
}

PKT_HOT void pkt_gfsk_rx(pkt_gfsk_rx_t *r, const int16_t *s, size_t n)
{
	// The index and the instant in registers between symbols (stores to the history could alias a uint8_t field)
	unsigned xi = r->xi;
	int32_t t = r->t;
	for (size_t i = 0; i < n; i++) {
		xi = (xi + 1u) & 15u;
		r->x[xi] = s[i];
		r->x[xi + 16u] = s[i];
		t -= T_ONE;
		if (t < T_ONE) {	// the next symbol instant is up to this sample
			r->xi = (uint8_t)xi;
			r->t = t;
			do {
				symbol(r);
			} while (r->t < T_ONE);
			t = r->t;
		}
	}
	r->xi = (uint8_t)xi;
	r->t = t;
}
