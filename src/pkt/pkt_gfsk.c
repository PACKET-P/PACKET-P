// GFSK 4800 on the FM audio path (pkt_gfsk.h)
#include "pkt_gfsk.h"

#include <string.h>

#include "pkt_tables.h"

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

bool pkt_gfsk_rx_init_baud(pkt_gfsk_rx_t *r, uint32_t baud, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	if (baud == PKT_GFSK_BAUD) {
		r->ups = 6u;	// 8 kHz to 48 kHz
		r->lpf = lpf48;
	} else if (baud == PKT_GFSK9600_BAUD) {
		r->ups = 4u;	// 24 kHz to 96 kHz
		r->lpf = lpf96;
	} else {
		return false;
	}
	r->taps = (uint8_t)(48u / r->ups);
	pkt_il2p_rx_init(&r->il2p, true, frame, ctx);
	return true;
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

static void point(pkt_gfsk_rx_t *r, int32_t v)
{
	int32_t vs = v * 256;	// x 256: room for the slow decay's steps at a weak signal (a few hundred counts)
	r->hi += (vs > r->hi) ? toward(vs - r->hi, 4) : toward(vs - r->hi, 12);
	r->lo += (vs < r->lo) ? toward(vs - r->lo, 4) : toward(vs - r->lo, 12);
	bool b = vs > r->hi / 2 + r->lo / 2;
	int32_t before = r->pll;
	r->pll = (int32_t)((uint32_t)r->pll + (uint32_t)PLL_STEP);
	if (before > 0 && r->pll < 0) {	// the middle of a symbol
		r->bits++;
		pkt_il2p_rx_bit(&r->il2p, b ? 1u : 0u);
		// The alternating preamble, either sense, two bits wrong allowed in 32 (on noise about one in 2^27 bits)
		r->pre_sh = (r->pre_sh << 1) | (b ? 1u : 0u);
		uint32_t x0 = r->pre_sh ^ 0x55555555u, x1 = r->pre_sh ^ 0xAAAAAAAAu;
		int n0 = 0, n1 = 0;
		while (x0 && n0 <= 2) { x0 &= x0 - 1u; n0++; }
		while (x1 && n1 <= 2) { x1 &= x1 - 1u; n1++; }
		if (n0 <= 2 || n1 <= 2)
			r->pre_hits++;
	}
	if (b != r->prev) {
		int32_t in = pkt_il2p_rx_busy(&r->il2p) ? INERTIA_LOCK : INERTIA_HUNT;
		r->pll = (int32_t)(((int64_t)r->pll * in) >> 16);
	}
	r->prev = b;
}

void pkt_gfsk_rx(pkt_gfsk_rx_t *r, const int16_t *s, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		r->xi = (uint8_t)((r->xi + 1u) & 15u);
		r->x[r->xi] = s[i];
		for (unsigned ph = 0; ph < r->ups; ph++) {	// the interpolated points up to this input sample
			int32_t acc = 0;
			for (unsigned j = 0; j < r->taps; j++) {
				acc += (int32_t)r->lpf[ph + r->ups * j] * r->x[(r->xi - j) & 15u];
			}
			point(r, acc >> 15);
		}
	}
}
