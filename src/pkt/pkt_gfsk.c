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

#define PLL_STEP	((int32_t)(0x100000000ll / 10))	// 10 points a symbol (48 kHz at 4800, 96 kHz at 9600)
#define INERTIA_LOCK	58327	// 0.89 x 65536: on a frame, transitions nudge the clock gently
#define INERTIA_HUNT	43909	// 0.67
// C4FSK 19200: the share of each neighbour symbol in a symbol's sample (Gaussian BT 0.6 at 9600 symbols/s through a
// receive chain flat to about 6 kHz: an alternating preamble arrives at 0.68 of a run of one level, (1 - 2a) / (1 + 2a)),
// taken out by a three-tap equalizer on the symbol samples. In 1/256
#define C4_ISI		24

// The table (tap j of phase ph at ph + ups x j) into the receiver's copy, each phase's taps in a row
static void load_lpf(pkt_gfsk_rx_t *r, const int16_t *t)
{
	unsigned taps = 48u / r->ups;
	for (unsigned ph = 0; ph < r->ups; ph++)
		for (unsigned j = 0; j < taps; j++)
			r->lpf[ph * taps + j] = t[ph + r->ups * j];
}

bool pkt_gfsk_rx_init_baud(pkt_gfsk_rx_t *r, uint32_t baud, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	if (baud == PKT_GFSK_BAUD) {
		r->ups = 6u;	// 8 kHz to 48 kHz
		load_lpf(r, lpf48);
	} else if (baud == PKT_GFSK9600_BAUD) {
		r->ups = 4u;	// 24 kHz to 96 kHz
		load_lpf(r, lpf96);
	} else {
		return false;
	}
	r->taps = (uint8_t)(48u / r->ups);
	r->levels = 2u;
	pkt_il2p_rx_init(&r->il2p, true, frame, ctx);
	return true;
}

void pkt_gfsk_rx_init_c4(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	(void)pkt_gfsk_rx_init_baud(r, PKT_GFSK9600_BAUD, frame, ctx);
	r->levels = 4u;
	load_lpf(r, lpf96w);
	pkt_il2p_rx_sync(&r->il2p, PKT_C4FSK_SYNC_WORD, 32u, 0xAAu, 2u);	// 16 symbols: two bits wrong, as the hat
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

static PKT_HOT void point(pkt_gfsk_rx_t *r, int32_t v)
{
	int32_t vs = v * 256;	// x 256: room for the slow decay's steps at a weak signal (a few hundred counts)
	r->hi += (vs > r->hi) ? toward(vs - r->hi, 4) : toward(vs - r->hi, 12);
	r->lo += (vs < r->lo) ? toward(vs - r->lo, 4) : toward(vs - r->lo, 12);
	int32_t mid = r->hi / 2 + r->lo / 2;
	if (r->levels == 4u && r->lv[0] != r->lv[3]) {
		mid = r->lv[1] / 2 + r->lv[2] / 2;	// the levels' own middle: an offset or a squashed side doesn't move it
	}
	bool b = vs > mid;
	int32_t before = r->pll;
	r->pll = (int32_t)((uint32_t)r->pll + (uint32_t)PLL_STEP);
	if (before > 0 && r->pll < 0) {	// the middle of a symbol
		r->bits++;
		if (r->levels == 4u) {
			// Each of the four levels tracked from the symbols decided as it, the thresholds halfway between: not the
			// envelope, whose peaks are runs of one outer level (ISI lifts them above a lone outer symbol), and a
			// receive copy that clips squashes one side. Started from the envelope (outer at its peaks), and an inner
			// level kept to a fifth to a half of its side's outer distance, so a preamble (all outer, a tone at half
			// the symbol rate that comes through well below the outer level) can't drag the inner ones with it
			int32_t *lv = r->lv;
			// Equalize and decide the symbol before this one: its neighbours' shares taken out
			int32_t prev = r->sv[1];
			int32_t eq = prev - (int32_t)(((int64_t)(r->sv[0] + vs - 2 * mid) * C4_ISI) >> 8);
			r->sv[0] = prev;
			r->sv[1] = vs;
			vs = eq;
			if (lv[0] == lv[3]) {
				int32_t o = r->hi / 2 - r->lo / 2;
				lv[0] = mid + o;
				lv[1] = mid + o / 3;
				lv[2] = mid - o / 3;
				lv[3] = mid - o;
			}
			unsigned d = vs > mid ? (vs > lv[0] / 2 + lv[1] / 2 ? 0u : 1u) : (vs > lv[2] / 2 + lv[3] / 2 ? 2u : 3u);
			lv[d] += toward(vs - lv[d], 4);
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
			pkt_gfsk_debug(vs, mid, (int32_t)d);
#endif
			pkt_il2p_rx_bit(&r->il2p, d >= 2u ? 1u : 0u);	// the sign: 0 above the middle (01, 00), 1 below (10, 11)
			pkt_il2p_rx_bit(&r->il2p, d == 0u || d == 3u ? 1u : 0u);	// outer: 01 +3, 11 -3; inner 00 +1, 10 -1
		} else if (r->sink != NULL) {
			unsigned f = r->sink(r->sink_mem, b ? 1u : 0u);	// G3RUH: its flags are the preamble
			r->sink_busy = (f & PKT_GFSK_SINK_BUSY) != 0;
			r->pre_hits += (f & PKT_GFSK_SINK_PREAMBLE) != 0;
		} else {
			pkt_il2p_rx_bit(&r->il2p, b ? 1u : 0u);
		}
		// The alternating preamble, either sense, two bits wrong allowed in 32 (on noise about one in 2^27 bits); not
		// G3RUH's, whose scrambled flags look like data
		r->pre_sh = (r->pre_sh << 1) | (b ? 1u : 0u);
		if (r->sink == NULL) {
			uint32_t x0 = r->pre_sh ^ 0x55555555u, x1 = r->pre_sh ^ 0xAAAAAAAAu;
			int n0 = 0, n1 = 0;
			while (x0 && n0 <= 2) { x0 &= x0 - 1u; n0++; }
			while (x1 && n1 <= 2) { x1 &= x1 - 1u; n1++; }
			if (n0 <= 2 || n1 <= 2)
				r->pre_hits++;
		}
	}
	if (b != r->prev) {
		int32_t in = pkt_gfsk_rx_in_frame(r) ? INERTIA_LOCK : INERTIA_HUNT;
		r->pll = (int32_t)(((int64_t)r->pll * in) >> 16);
	}
	r->prev = b;
}

PKT_HOT void pkt_gfsk_rx(pkt_gfsk_rx_t *r, const int16_t *s, size_t n)
{
	unsigned ups = r->ups, taps = r->taps;
	for (size_t i = 0; i < n; i++) {
		r->xi = (uint8_t)((r->xi + 1u) & 15u);
		r->x[r->xi] = s[i];
		r->x[r->xi + 16u] = s[i];
		const int16_t *h = &r->x[r->xi + 16u], *c = r->lpf;
		for (unsigned ph = 0; ph < ups; ph++, c += taps) {	// the interpolated points up to this input sample
			int32_t acc = 0;
			if (taps == 12u) {	// x4 (9600 symbols/s): the loop unrolled
				for (unsigned j = 0; j < 12u; j++) {
					acc += (int32_t)c[j] * h[-(int)j];
				}
			} else {
				for (unsigned j = 0; j < taps; j++) {
					acc += (int32_t)c[j] * h[-(int)j];
				}
			}
			point(r, acc >> 15);
		}
	}
}
