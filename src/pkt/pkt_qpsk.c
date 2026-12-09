// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// QPSK 3600 on the FM audio path (pkt_qpsk.h)
#include "pkt_qpsk.h"

#include <string.h>

#include "pkt_tables.h"

#define UNITS_PER_SAMPLE	9	// 1/40 symbol
#define HALF			(QPSK_SPAN * QPSK_RES / 2)	// 120
#define CAR_STEP		33	// 1650 Hz in 1/160 cycle a sample
#define COS_OFF			40	// a quarter cycle

// Quarter turns of phase change per dibit (11 -> 0, 10 -> +1, 01 -> +3, 00 -> +2)
static const uint8_t turns[4] = {2, 3, 1, 0};
static const int8_t ci[4] = {1, 0, -1, 0}, cq[4] = {0, 1, 0, -1};

void pkt_qpsk_tx_start(pkt_qpsk_tx_t *t, const uint8_t *bytes, size_t nbytes, int16_t amp)
{
	t->bytes = bytes;
	t->nsyms = (uint32_t)nbytes * 4u;
	t->next = 0;
	t->ph = 0;
	t->n = 0;
	t->total = (t->nsyms * QPSK_RES + HALF) / UNITS_PER_SAMPLE + 1u;
	t->amp = amp;
}

// Symbol k's cumulative phase: symbols are asked for in rising order, at most 7 behind the newest
static uint8_t phase_of(pkt_qpsk_tx_t *t, uint32_t k)
{
	while (t->next <= k) {
		uint8_t d = (uint8_t)((t->bytes[t->next >> 2] >> (6u - 2u * (t->next & 3u))) & 3u);
		t->ph = (uint8_t)((t->ph + turns[d]) & 3u);
		t->ring[t->next & 7u] = t->ph;
		t->next++;
	}
	return t->ring[k & 7u];
}

size_t pkt_qpsk_tx_pcm(pkt_qpsk_tx_t *t, int16_t *out, size_t max)
{
	size_t w = 0;
	while (w < max && t->n < t->total) {
		int32_t p = (int32_t)(t->n * UNITS_PER_SAMPLE);
		int32_t i = 0, q = 0;
		int32_t k0 = p - HALF <= 0 ? 0 : (p - HALF + QPSK_RES - 1) / QPSK_RES;
		for (int32_t k = k0; k * QPSK_RES <= p + HALF && (uint32_t)k < t->nsyms; k++) {
			int32_t idx = p - k * QPSK_RES + HALF;
			uint8_t ph = phase_of(t, (uint32_t)k);
			i += ci[ph] * qpsk_rrc[idx];
			q += cq[ph] * qpsk_rrc[idx];
		}
		uint32_t c = (t->n * CAR_STEP) % 160u;
		// sin(wt + phase) = i sin(wt) + q cos(wt): Q14 pulses x Q15 sine, then x amp; the shaped envelope peaks
		// near 1.25 x a symbol, so a symbol is 0.75 of amp
		int64_t v = (int64_t)i * sin160[c] + (int64_t)q * sin160[(c + COS_OFF) % 160u];
		v = (v >> 15) * t->amp * 3 / (4 * 16384);
		out[w++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		t->n++;
	}
	return w;
}

#ifdef PKT_QPSK_TAP
void pkt_qpsk_tap(const pkt_qpsk_rx_t *r, unsigned dibit, int32_t i, int32_t q);	// the bench's view of each decision
#endif

// --- Receiver (docs/QPSK-RECEIVER.md) ---
//
// Per input sample: mix to baseband. Per symbol: the matched filter at the symbol instant and half a symbol before
// it, and Gardner timing on those. Both, brought to a common level and turned by the carrier loop, go into a history
// at T/2. The equalizer (a short T/2 complex FIR) gives the newest symbol a tentative decision, the nearest axis,
// which drives its LMS adaptation, the carrier loop and the DCD. The decision that is kept is made PKT_QPSK_LAG
// symbols later, the same history through the taps as they are by then: a burst starts with taps that know nothing
// of the channel, and through a voice band-pass the first few dozen symbols (the sync word and the IL2P header) would
// decide wrong until the taps had learnt it. When the data begins the taps are set up afresh from those first
// symbols (pass_start). The dibit is the change of quadrant from the symbol before.

#define A_NOM		2048	// a symbol's amplitude at the equalizer (Q11)
#define X_MAX		16383
#define W_ONE		(1 << 20)	// taps, Q20
#define EQ_D		PKT_QPSK_EQ_CENTER	// the centre tap: the output is the symbol EQ_D / 2 before the newest
#define HMASK		(PKT_QPSK_HIST - 1u)
#define TH_RAD		683565276	// a radian of carrier phase (2^32 a cycle)

static void eq_reset(pkt_qpsk_rx_t *r)
{
	memset(r->wr, 0, sizeof(r->wr));
	memset(r->wi, 0, sizeof(r->wi));
	r->wr[EQ_D] = W_ONE;
}

void pkt_qpsk_rx_init(pkt_qpsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	r->t = HALF + QPSK_RES;	// the first instant with a whole pulse of samples before it
	r->pwr = 1;
	r->gain = 1 << 16;
	eq_reset(r);
	pkt_il2p_rx_init(&r->il2p, true, frame, ctx);
}

// The matched filter at instant t (1/40 symbol units): sum over the samples within the pulse
static void mf(const pkt_qpsk_rx_t *r, int64_t t, int32_t *oi, int32_t *oq)
{
	int64_t k0 = (t - HALF + UNITS_PER_SAMPLE - 1) / UNITS_PER_SAMPLE;
	int64_t k1 = (t + HALF) / UNITS_PER_SAMPLE;
	int32_t i = 0, q = 0;
	for (int64_t k = k0; k <= k1; k++) {
		int32_t idx = (int32_t)(t - k * UNITS_PER_SAMPLE) + HALF;
		uint32_t at = (uint32_t)k & (PKT_QPSK_RING - 1u);
		i += r->ri[at] * qpsk_rrc[idx];
		q += r->rq[at] * qpsk_rrc[idx];
	}
	*oi = i >> 14;
	*oq = q >> 14;
}

static uint32_t isqrt(uint32_t v)
{
	uint32_t r = 0;
	for (uint32_t b = 1u << 30; b != 0; b >>= 2) {
		if (v >= r + b) {
			v -= r + b;
			r = (r >> 1) + b;
		} else {
			r >>= 1;
		}
	}
	return r;
}

// atan2(y, x) for x > 0, Q12 radians (to about 0.005)
static int32_t iatan2(int32_t y, int32_t x)
{
	int32_t ay = y < 0 ? -y : y, a;
	if (ay <= x) {
		int32_t t = (int32_t)(((int64_t)ay << 12) / x);	// Q12
		a = (t * 3217 >> 12) + (int32_t)((int64_t)t * (4096 - t) >> 12) * 1118 / 4096;	// pi/4 t + 0.273 t (1 - t)
	} else {
		int32_t t = (int32_t)(((int64_t)x << 12) / ay);
		a = 6434 - ((t * 3217 >> 12) + (int32_t)((int64_t)t * (4096 - t) >> 12) * 1118 / 4096);
	}
	return y < 0 ? -a : a;
}

static int16_t clamp_x(int64_t v)
{
	return (int16_t)(v > X_MAX ? X_MAX : v < -X_MAX ? -X_MAX : v);
}

static int32_t isin(uint32_t th)	// Q15, phase 2^32 a cycle
{
	return sin160[((th >> 16) * 160u) >> 16];
}

// A matched filter output, at the equalizer's level and turned by the carrier loop, into the T/2 history
static void push(pkt_qpsk_rx_t *r, int32_t i, int32_t q, int32_t c, int32_t sn)
{
	int64_t a = ((int64_t)i * r->gain) >> 16, b = ((int64_t)q * r->gain) >> 16;
	r->hp = (uint8_t)((r->hp + 1u) & HMASK);
	r->xr[r->hp] = clamp_x((a * c + b * sn) >> 15);
	r->xi[r->hp] = clamp_x((b * c - a * sn) >> 15);
}

// sqrt of a unit vector (Q14): the half angle
static void half_angle(int32_t *c, int32_t *s)
{
	int32_t c1 = (int32_t)isqrt((uint32_t)(16384 + *c) * 8192u), s1 = (int32_t)isqrt((uint32_t)(16384 - *c) * 8192u);
	*c = c1;
	*s = *s < 0 ? -s1 : s1;
}

// The turn that takes summed fourth powers (c, s) to the nearest axis: minus a quarter of their angle, Q14
static void quarter(int32_t c, int32_t s, int32_t *oc, int32_t *os)
{
	while (c > 32767 || c < -32767 || s > 32767 || s < -32767) {
		c >>= 1;
		s >>= 1;
	}
	int32_t m = (int32_t)isqrt((uint32_t)(c * c + s * s));
	if (m == 0) {
		c = 1;
		s = 0;
		m = 1;
	}
	c = c * 16384 / m;
	s = s * 16384 / m;
	half_angle(&c, &s);
	half_angle(&c, &s);
	*oc = c;
	*os = -s;
}

// Taps back to rest (`at`: 0 the centre tap; -1/+1 half on it and half on the one before/after, a quarter symbol
// either way), turned by minus the angle the summed fourth powers give, to the nearest axis
static void eq_turn(pkt_qpsk_rx_t *r, int at)
{
	int32_t c, s;
	quarter(r->c4, r->s4, &c, &s);
	memset(r->wr, 0, sizeof(r->wr));
	memset(r->wi, 0, sizeof(r->wi));
	if (at == 0) {
		r->wr[EQ_D] = c * 64;
		r->wi[EQ_D] = s * 64;
	} else {
		r->wr[EQ_D] = r->wr[EQ_D + at] = c * 32;
		r->wi[EQ_D] = r->wi[EQ_D + at] = s * 32;
	}
}

// The equalizer on the history `back` entries before the newest
static void eq(const pkt_qpsk_rx_t *r, unsigned back, int32_t *oi, int32_t *oq)
{
	int32_t yr = 0, yi = 0;
	for (unsigned j = 0; j < PKT_QPSK_EQ_TAPS; j++) {
		unsigned at = (r->hp - back - j) & HMASK;
		int32_t wr = r->wr[j] >> 8, wi = r->wi[j] >> 8, xr = r->xr[at], xi = r->xi[at];
		yr += (wr * xr - wi * xi) >> 4;
		yi += (wr * xi + wi * xr) >> 4;
	}
	*oi = yr >> 8;
	*oq = yi >> 8;
}

// Quadrant of the axis nearest (x, y): 0 +I, 1 +Q, 2 -I, 3 -Q
static unsigned quadrant(int32_t x, int32_t y);
static int32_t coherence(int32_t zr, int32_t zi, int32_t *s4);
static const int8_t axr[4] = {1, 0, -1, 0}, axi[4] = {0, 1, 0, -1};

// One LMS step on the symbol `back` entries before the newest: w_j += mu e conj(x_j), e from the nearest axis.
// Returns |e|^2 / 2^8
static uint32_t lms(pkt_qpsk_rx_t *r, unsigned back, unsigned sh)
{
	int32_t yr, yi;
	eq(r, back, &yr, &yi);
	unsigned q = quadrant(yr, yi);
	int32_t er = axr[q] * A_NOM - yr, ei = axi[q] * A_NOM - yi;
	er = er > 8191 ? 8191 : er < -8191 ? -8191 : er;
	ei = ei > 8191 ? 8191 : ei < -8191 ? -8191 : ei;
	for (unsigned j = 0; j < PKT_QPSK_EQ_TAPS; j++) {
		unsigned at = (r->hp - back - j) & HMASK;
		int32_t xr = r->xr[at], xi = r->xi[at];
		r->wr[j] += (er * xr + ei * xi) >> sh;
		r->wi[j] += (ei * xr - er * xi) >> sh;
	}
	return (uint32_t)(er * er + ei * ei) >> 8;
}

static unsigned quadrant(int32_t x, int32_t y)
{
	if ((x < 0 ? -x : x) >= (y < 0 ? -y : y)) {
		return x >= 0 ? 0u : 2u;
	}
	return y >= 0 ? 1u : 3u;
}

#if PKT_QPSK_EQ_PASSES
// The data has begun and PKT_QPSK_LAG of its symbols are in the history; none is kept yet. The taps start again,
// turned to the data's angle (from rest they learn slowly or wrongly from a constellation near 45 degrees), and a few
// LMS passes over those symbols, oldest first, take them most of the way to the channel before the kept decisions
// reach the burst's sync word. Three starts, the instant as it is and a quarter symbol either side (the timing found
// on the reversals can sit where the taps learn badly through a voice band-pass): the one that fits best is kept
__attribute__((noinline)) static void pass_start(pkt_qpsk_rx_t *r)	// rare: kept out of symbol()'s registers
{
	int32_t bwr[PKT_QPSK_EQ_TAPS], bwi[PKT_QPSK_EQ_TAPS];
	uint32_t best = UINT32_MAX;
#if PKT_QPSK_WARM
	// A frame after another in the same key-up: the taps as the last frame left them, turned to this frame's angle
	// (a transmitter that modulates each frame afresh, as pdn-soundmodem does, starts each at a new carrier phase
	// and a new instant). They are kept, untaught on these symbols, unless a fresh start fits them clearly better
	// (by half: a fresh start's passes fit the very symbols they are scored on), and when they fit well no fresh start
	// is tried at all; kept, they go on learning slowly
	uint32_t warm_mse = UINT32_MAX;
	if (r->warm) {
		int32_t c4 = 0, s4 = 0, c, s;
		for (unsigned k = 0; k < PKT_QPSK_LAG; k++) {
			// y^4, unnormalized (no divisions: the taps already hold the level near A_NOM)
			int32_t yr, yi;
			eq(r, 2u * k, &yr, &yi);
			yr = yr > 8191 ? 8191 : yr < -8191 ? -8191 : yr;
			yi = yi > 8191 ? 8191 : yi < -8191 ? -8191 : yi;
			int32_t ar = (yr * yr - yi * yi) >> 12, ai = (2 * yr * yi) >> 12;
			c4 += (ar * ar - ai * ai) >> 12;
			s4 += (2 * ar * ai) >> 12;
		}
		quarter(c4, s4, &c, &s);
		warm_mse = 0;
		for (unsigned j = 0; j < PKT_QPSK_EQ_TAPS; j++) {
			int32_t wr = r->wr[j], wi = r->wi[j];
			r->wr[j] = bwr[j] = (int32_t)(((int64_t)wr * c - (int64_t)wi * s) >> 14);
			r->wi[j] = bwi[j] = (int32_t)(((int64_t)wr * s + (int64_t)wi * c) >> 14);
		}
		for (unsigned k = 0; k < PKT_QPSK_LAG; k++) {
			int32_t yr, yi;
			eq(r, 2u * k, &yr, &yi);
			unsigned q = quadrant(yr, yi);
			int32_t er = axr[q] * A_NOM - yr, ei = axi[q] * A_NOM - yi;
			er = er > 8191 ? 8191 : er < -8191 ? -8191 : er;
			ei = ei > 8191 ? 8191 : ei < -8191 ? -8191 : ei;
			warm_mse += (uint32_t)(er * er + ei * ei) >> 8;
		}
		best = warm_mse / 2;
	}
	if (warm_mse < PKT_QPSK_LAG * (A_NOM * A_NOM / 16 >> 8)) {
		r->adapted = PKT_QPSK_EQ_FAST;	// they fit (-12 dB): kept, no fresh starts tried, and slow from here
		r->warm = false;
		r->syncs0 = (uint16_t)r->il2p.syncs;
		return;
	}
#endif
	for (int at = -PKT_QPSK_EQ_STARTS / 2; at <= PKT_QPSK_EQ_STARTS / 2; at++) {
		eq_turn(r, at);
		uint32_t mse = 0;
		for (unsigned p = 0; p < PKT_QPSK_EQ_PASSES; p++) {
			mse = 0;
			for (unsigned k = PKT_QPSK_LAG; k-- > 0;) {
				mse += lms(r, 2u * k, 2u + PKT_QPSK_EQ_MU);
			}
		}
		if (mse < best) {
			best = mse;
			memcpy(bwr, r->wr, sizeof(bwr));
			memcpy(bwi, r->wi, sizeof(bwi));
		}
	}
	memcpy(r->wr, bwr, sizeof(bwr));
	memcpy(r->wi, bwi, sizeof(bwi));
#if PKT_QPSK_WARM
	if (r->warm && best == warm_mse / 2) {
		r->adapted = PKT_QPSK_EQ_FAST;	// the taps kept: slow from here
	}
#endif
	r->warm = false;
	r->syncs0 = (uint16_t)r->il2p.syncs;
}
#endif

// Dibit for a phase change of n quarter turns (the inverse of turns[])
static const uint8_t dibit_of[4] = {3, 2, 0, 1};

// cos 4(arg z) x 256: +256 on an axis, about 0 on noise, -256 for nothing at all; *s4: sin 4(arg z) x 256
static int32_t coherence(int32_t zr, int32_t zi, int32_t *s4)
{
	while (zr > 16383 || zr < -16383 || zi > 16383 || zi < -16383) {
		zr >>= 2;
		zi >>= 2;
	}
	int32_t m = zr * zr + zi * zi;
	if (m == 0) {
		*s4 = 0;
		return -256;
	}
	int32_t c2 = (int32_t)((int64_t)(zr * zr - zi * zi) * 256 / m), s2 = (int32_t)((int64_t)(2 * zr * zi) * 256 / m);
	*s4 = (2 * c2 * s2) >> 8;
	return (c2 * c2 - s2 * s2) >> 8;	// cos 4a = cos^2 2a - sin^2 2a
}

static void symbol(pkt_qpsk_rx_t *r)
{
	int32_t mi, mq, si, sq;
	mf(r, r->t - QPSK_RES / 2, &mi, &mq);
	mf(r, r->t, &si, &sq);
	int32_t c = isin(r->th + 0x40000000u), sn = isin(r->th);
	push(r, mi, mq, c, sn);
	push(r, si, sq, c, sn);

	// Tentative: the newest symbol through the taps as they are
	int32_t yr, yi;
	eq(r, 0, &yr, &yi);
	unsigned q = quadrant(yr, yi);

	// The turn from the last tentative symbol
	int32_t zr = (int32_t)(((int64_t)yr * r->yr1 + (int64_t)yi * r->yi1) >> 11);
	int32_t zi = (int32_t)(((int64_t)yi * r->yr1 - (int64_t)yr * r->yi1) >> 11);
	r->yr1 = yr;
	r->yi1 = yi;
	// A reversal: the turn from the last within 45 degrees of half a cycle, whatever the decisions (an offset
	// carrier walks the reversals across the decision boundaries)
	bool rv = zr < 0 && -zr > (zi < 0 ? -zi : zi);
	r->rev = (uint8_t)(rv ? (r->rev < 255u ? r->rev + 1u : 255u) : 0u);
	// DCD: how near the turns sit to quarter cycles (their fourth power), over about 32 symbols
	int32_t s4;
	r->dcd_c += (coherence(zr, zi, &s4) - r->dcd_c) / 32;
	bool was = r->dcd;
	if (r->dcd_c >= PKT_QPSK_DCD_ON) {
		r->dcd = true;
	} else if (r->dcd_c <= PKT_QPSK_DCD_OFF) {
		r->dcd = false;
	}
#if PKT_QPSK_DCD_RESET
	if (was && !r->dcd) {
		r->drop = PKT_QPSK_LAG + 1u;	// the carrier went: once its last kept symbol is out, reset the deframer
	}
#endif
	(void)was;

	// Carrier: an offset of the audio carrier (a modem off frequency; an FM link's own audio is on it) turns the
	// constellation a little each symbol, faster than the LMS follows. The preamble's reversals show it plainly, the
	// same point every other symbol: their turns, summed over the run, give the frequency when the data begins. On
	// data, once the taps are set, a decision-directed loop holds the phase and follows the frequency. No carrier:
	// the frequency drifts back to nothing
	if (!r->dcd) {
		r->fr -= r->fr / 64;
		r->fc = r->fs = 0;
		r->fn = 0;
	} else if (r->rev >= PKT_QPSK_REV_RUN + 4u) {
		// Against the symbol four back: four symbols' turn, finer than one, and clear of the noise neighbours share
		// (an FM receiver's noise is far from white). Each a unit vector, near enough, so that a click counts no
		// more than any other symbol
		unsigned a = (r->hp - EQ_D) & HMASK, b = (a - 8u) & HMASK;
		int32_t ur = (r->xr[a] * r->xr[b] + r->xi[a] * r->xi[b]) >> 8;
		int32_t ui = (r->xi[a] * r->xr[b] - r->xr[a] * r->xi[b]) >> 8;
		int32_t m = (ur < 0 ? -ur : ur) + (ui < 0 ? -ui : ui);
		if (m > 0) {
			r->fc += (int32_t)((int64_t)ur * 1024 / m);
			r->fs += (int32_t)((int64_t)ui * 1024 / m);
			r->fn++;
		}
	} else {
		if (r->fc > 0 && r->rev == 0 && r->qrun >= 40u) {
			// The first data symbol after a long run: the run's mean turn, four symbols' worth (Q12 radians). Small
			// ones are taken for noise, the more so when the turns scatter (their sum's length against their count)
			int32_t f = iatan2(r->fs, r->fc);
			int32_t dead = r->fc * 2 >= (int32_t)r->fn * 1024 ? PKT_QPSK_FDEAD : 4 * PKT_QPSK_FDEAD;
			if (f > dead || f < -dead) {
				r->fr += f * (TH_RAD >> 14);
			}
		}
		r->fc = r->fs = 0;
		r->fn = 0;
		if (r->adapted >= PKT_QPSK_LAG) {
			int32_t pe = axr[q] * yi - axi[q] * yr;	// Im{y conj(a)} / A: angle, Q11
			pe = pe > A_NOM ? A_NOM : pe < -A_NOM ? -A_NOM : pe;
			r->th += (uint32_t)(pe * PKT_QPSK_PLL_KP);
			r->fr += pe * PKT_QPSK_PLL_KI;
		}
	}
	r->qrun = r->rev >= PKT_QPSK_REV_RUN ? (r->qrun < 255u ? r->qrun + 1u : 255u) : (r->rev == 0 ? 0 : r->qrun);
	r->fr = r->fr > PKT_QPSK_FR_MAX ? PKT_QPSK_FR_MAX : r->fr < -PKT_QPSK_FR_MAX ? -PKT_QPSK_FR_MAX : r->fr;
	r->th += (uint32_t)r->fr;

	if (r->dcd) {
#if PKT_QPSK_EQ_TAPS > 1
		// LMS: not on the preamble's reversals, which show the taps two frequencies only (taught on them they decide
		// the data worse than untaught). Fast while the taps are new to the burst, then slow: less noise in them
#if PKT_QPSK_WARM && PKT_QPSK_EQ_PASSES
		if (r->rev >= PKT_QPSK_WARM && r->adapted > PKT_QPSK_LAG) {
			// A preamble again with the carrier still up: another frame of the key-up follows. Set up again as for
			// a new burst, with the taps as they are as one more start
			r->adapted = 0;
			r->c4 = r->s4 = 0;
			r->warm = (uint16_t)r->il2p.syncs != r->syncs0;	// only after a frame: taps taught on noise are no start
		}
#endif
		if (r->rev < PKT_QPSK_REV_RUN) {
			lms(r, 0, 2u + (r->adapted < PKT_QPSK_EQ_FAST && !r->warm ? PKT_QPSK_EQ_MU : PKT_QPSK_EQ_MU2));
			r->adapted += r->adapted < 65535u;
#if PKT_QPSK_EQ_PASSES
			if (r->adapted <= PKT_QPSK_LAG) {
				// The data's own angle: the matched filter's symbols to the fourth power
				int32_t s4d;
				r->c4 += coherence(r->xr[(r->hp - EQ_D) & HMASK], r->xi[(r->hp - EQ_D) & HMASK], &s4d);
				r->s4 += s4d;
			}
			if (r->adapted == PKT_QPSK_LAG) {
				pass_start(r);
			}
#endif
		}
#endif
	} else {
		// No carrier: the taps drift back to rest
		r->adapted = 0;
		r->c4 = r->s4 = 0;
		r->warm = false;
#if PKT_QPSK_EQ_TAPS > 1
		for (unsigned j = 0; j < PKT_QPSK_EQ_TAPS; j++) {
			r->wr[j] += ((j == EQ_D ? W_ONE : 0) - r->wr[j]) >> 5;
			r->wi[j] -= r->wi[j] >> 5;
		}
#endif
	}

	// The decision kept: PKT_QPSK_LAG symbols back, through the taps as they are now
	int32_t dr, di;
	eq(r, 2u * PKT_QPSK_LAG, &dr, &di);
	unsigned qd = quadrant(dr, di), d;
#if PKT_QPSK_COHERENT
	d = dibit_of[(qd - r->qd) & 3u];
#else
	{
		int64_t ur = (int64_t)dr * r->dr1 + (int64_t)di * r->di1, ui = (int64_t)di * r->dr1 - (int64_t)dr * r->di1;
		int64_t ar = ur < 0 ? -ur : ur, ai = ui < 0 ? -ui : ui;
		d = dibit_of[ar >= ai ? (ur >= 0 ? 0u : 2u) : (ui >= 0 ? 1u : 3u)];
	}
#endif
	r->qd = (uint8_t)qd;
	r->dr1 = dr;
	r->di1 = di;
#ifdef PKT_QPSK_TAP
	pkt_qpsk_tap(r, d, dr, di);
#endif
	pkt_il2p_rx_bit(&r->il2p, d >> 1);
	pkt_il2p_rx_bit(&r->il2p, d & 1u);
	if (r->drop != 0 && --r->drop == 0) {
		pkt_il2p_rx_reset(&r->il2p);	// whatever it holds now is noise
	}
	r->syms++;

	// Gardner: e = Re{(y[k-1] - y[k]) conj(y[k - 1/2])}, positive when the instant is early
	int64_t e = (int64_t)(r->pi - si) * mi + (int64_t)(r->pq - sq) * mq;
	int32_t p = (int32_t)(((int64_t)si * si + (int64_t)sq * sq) >> 8);
	r->pwr += (p - r->pwr) >> 4;
	if (r->pwr < 1) {
		r->pwr = 1;
	}
	int32_t en = (int32_t)((e >> 8) * 256 / r->pwr);	// x 256 of the power: about +-256 at a quarter symbol off
	bool locked = pkt_il2p_rx_busy(&r->il2p) || r->dcd;
	if (!pkt_il2p_rx_busy(&r->il2p) && (!r->dcd || (r->rev >= PKT_QPSK_REV_RUN && r->adapted == 0))) {
		// The equalizer's level from the same power, held once the data begins: gain = A_NOM / amplitude
		uint32_t a = isqrt((uint32_t)r->pwr) << 4;	// pwr is the power / 256
		r->gain = (int32_t)(((int64_t)A_NOM << 16) / (a ? a : 1));
		if (r->gain > (1 << 24)) {
			r->gain = 1 << 24;
		}
	}
	// Hunting: a fast loop that locks inside a short preamble (50 ms = 90 symbols of reversals, the strongest timing
	// signal there is) and an integrator that leaks, so silence or noise between bursts leaves nothing behind. With
	// a signal in hand (the DCD): slow, the T/2 equalizer taking up what the loop leaves; through a voice band-pass
	// Gardner's error is mostly pattern noise, which a quick loop follows off the eye
	int32_t step;
	if (locked) {
		r->terr += en;
		step = en / PKT_QPSK_LOCK_KP + r->terr / PKT_QPSK_LOCK_KI;	// proportional and integral, 1/40 symbol
		step = step > 4 ? 4 : step < -4 ? -4 : step;
	} else {
		r->terr -= r->terr / 16;
		step = en / 24;
		step = step > 6 ? 6 : step < -6 ? -6 : step;
	}
	r->pi = si;
	r->pq = sq;
	r->t += QPSK_RES + step;
}

void pkt_qpsk_rx(pkt_qpsk_rx_t *r, const int16_t *s, size_t n)
{
	for (size_t j = 0; j < n; j++) {
		uint32_t c = (r->n * CAR_STEP) % 160u;
		uint32_t at = r->n & (PKT_QPSK_RING - 1u);
		r->ri[at] = (int16_t)(((int32_t)s[j] * sin160[c]) >> 15);
		r->rq[at] = (int16_t)(((int32_t)s[j] * sin160[(c + COS_OFF) % 160u]) >> 15);
		r->n++;
		// A symbol is due once its pulse's last sample is in
		while ((r->t + HALF) / UNITS_PER_SAMPLE < (int64_t)r->n) {
			symbol(r);
		}
	}
}
