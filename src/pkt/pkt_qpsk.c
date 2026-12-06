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

void pkt_qpsk_rx_init(pkt_qpsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	r->t = HALF + QPSK_RES;	// the first instant with a whole pulse of samples before it
	r->pwr = 1;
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

static void symbol(pkt_qpsk_rx_t *r)
{
	int32_t mi, mq, si, sq;
	mf(r, r->t - QPSK_RES / 2, &mi, &mq);
	mf(r, r->t, &si, &sq);
	// Differential decision: the phase change from the last symbol
	int64_t zr = (int64_t)si * r->pi + (int64_t)sq * r->pq;
	int64_t zi = (int64_t)sq * r->pi - (int64_t)si * r->pq;
	unsigned d;
	if ((zr < 0 ? -zr : zr) >= (zi < 0 ? -zi : zi)) {
		d = zr >= 0 ? 3u : 0u;	// 0 deg: 11; 180: 00
	} else {
		d = zi >= 0 ? 2u : 1u;	// +90: 10; +270: 01
	}
	pkt_il2p_rx_bit(&r->il2p, d >> 1);
	pkt_il2p_rx_bit(&r->il2p, d & 1u);
	r->syms++;
	// Gardner: e = Re{(y[k-1] - y[k]) conj(y[k - 1/2])}, positive when the instant is early
	int64_t e = (int64_t)(r->pi - si) * mi + (int64_t)(r->pq - sq) * mq;
	int32_t p = (int32_t)(((int64_t)si * si + (int64_t)sq * sq) >> 8);
	r->pwr += (p - r->pwr) >> 4;
	if (r->pwr < 1) {
		r->pwr = 1;
	}
	int32_t en = (int32_t)((e >> 8) * 256 / r->pwr);	// x 256 of the power: about +-256 at a quarter symbol off
	// Hunting (no frame in hand): a fast loop that locks inside a short preamble (50 ms = 90 symbols of reversals,
	// the strongest timing signal there is) and an integrator that leaks, so silence or noise between bursts leaves
	// nothing behind. Reading a frame: slow and steady
	int32_t step;
	if (pkt_il2p_rx_busy(&r->il2p)) {
		r->terr += en;
		step = en / 64 + r->terr / 4096;	// proportional and integral, in 1/40 symbol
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
