// OFDM-FM at 24 kHz (pkt_ofdm.h): the burst format is pdn-soundmodem's (OfdmFmBurstCodec.cs), read and written
// in fixed point. Symbols are numbered from the sync symbol: 0 sync, 1 geometry-0 reference, 2 header, then
// (geometry 1) 3 the payload reference and 4.. the payload, or (geometry 0) 3.. the payload.
#include "pkt_ofdm.h"

#include <string.h>

#include "pkt_ofdm_tables.h"

#define N		PKT_OFDM_N
#define CP		PKT_OFDM_CP
#define SYM		PKT_OFDM_SYM
#define FIRST		PKT_OFDM_FIRST
#define RING_MASK	(PKT_OFDM_RING - 1u)
#define HDR_BITS	52u	// geometry 4, constellation 4, coding 4, length 12, recommendation 12, CRC 16
#define HDR_CODED	104u	// K=9 rate 1/2
#define HDR_STRIDE	51u	// pdn's Coprime(104): header bit slot of data carrier d = d x 51 mod 104
#define ONE		4096	// Q12
#define SQRT2		5793	// Q12

enum { HUNT, TRACK, SYMS };

typedef struct {
	uint16_t total, data;
	uint8_t npil;
	const uint8_t *pil;
} layout_t;

static const layout_t lay[2] = {
	{PKT_OFDM_G0, 112, 4, ofdm_pil0},
	{PKT_OFDM_G1, 240, 8, ofdm_pil1},
};
#define ACQ	(&lay[0])

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/PeakLimitFor (10^(dB / 20), Q12)
static int32_t peak_limit(unsigned bits)
{
	return bits <= 2 ? 7284 : bits == 3 ? 9170 : bits == 4 ? 10289 : bits == 5 ? 10898 : 12953;
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/ErrorCap (0.6 of half the minimum distance, Q12)
static int32_t error_cap(unsigned bits)
{
	return bits == 1 ? 2458 : (int32_t)((ofdm_qam_a[bits] * 1229 + 1024) >> 11);	// 2 A x 0.3
}

static bool bits_ok(unsigned bits)
{
	return bits >= 1 && bits <= 8 && bits != 3;	// 8-PSK is not rectangular: not carried here
}

// ---------------------------------------------------------------------------------------------------------------
// Transmit

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/HeaderSymbols (the header's 52 bits)
static void header_bits(uint8_t *h, unsigned geometry, unsigned bits, unsigned coding, unsigned len)
{
	h[0] = (uint8_t)((geometry << 4) | bits);
	h[1] = (uint8_t)((coding << 4) | (len >> 8));
	h[2] = (uint8_t)len;
	h[3] = 0;	// no rate recommendation: geometry 0, constellation 0 (none), coding 0
	h[4] = 0;
	uint16_t crc = ofdm_crc16_x25(h, 5);
	h[4] |= (uint8_t)(crc >> 12);
	h[5] = (uint8_t)(crc >> 4);
	h[6] = (uint8_t)(crc << 4);
}

static unsigned header_bit(const ofdm_code_t *hc, const uint8_t *hdr, unsigned slot)
{
	// slot is the interleaved position; the coded bit there is i = slot x 67^-1 mod 104 (67 = ChooseB(104))
	return (unsigned)ofdm_coded_bit(hc, hdr, HDR_BITS, (slot * 59u) % HDR_CODED);
}

bool pkt_ofdm_tx_start(pkt_ofdm_tx_t *t, pkt_ofdm_mode_t mode, const uint8_t *frame, size_t n, int16_t amp,
		       unsigned lead_in)
{
	if (n > PKT_OFDM_MAX_PAYLOAD || mode.geometry > 1 || !bits_ok(mode.bits) || !ofdm_code_init(&t->code, mode.coding)) {
		return false;
	}
	t->mode = mode;
	t->amp = amp;
	t->len = (uint16_t)n;
	memcpy(t->frame, frame, n);
	uint16_t crc = ofdm_crc16_x25(frame, n);
	t->frame[n] = (uint8_t)crc;
	t->frame[n + 1] = (uint8_t)(crc >> 8);
	ofdm_scramble(t->frame, n + 2);
	t->nbits = (uint32_t)(n + 2) * 8u;
	t->ncoded = ofdm_coded_bits(&t->code, t->nbits);
	t->binv = ofdm_inv_mod(ofdm_gp_b(t->ncoded), t->ncoded);
	uint32_t per = (uint32_t)lay[mode.geometry].data * mode.bits;
	t->lead_in = (uint16_t)lead_in;
	t->pay_from = (uint16_t)(lead_in + 3u + (mode.geometry ? 1u : 0u));
	t->nsym = (uint16_t)(t->pay_from + (t->ncoded + per - 1u) / per);
	t->sym = 0;
	t->pos = SYM;
	header_bits(t->hdr, mode.geometry, mode.bits, mode.coding, (unsigned)n);
	return true;
}

static inline bool is_pilot(const layout_t *L, unsigned c, unsigned *next)
{
	if (*next < L->npil && L->pil[*next] == c) {
		(*next)++;
		return true;
	}
	return false;
}

// Keep the bins of L's band only, scaled by 1 / N (a forward transform's output back to carrier units)
static void band_limit(int32_t *x, const layout_t *L)
{
	unsigned lo = FIRST, hi = FIRST + L->total;
	for (unsigned k = 0; k < N / 2; k++) {
		if (k < lo || k >= hi) {
			x[2 * k] = x[2 * k + 1] = 0;
		} else {
			x[2 * k] = (x[2 * k] + 512) >> 10;
			x[2 * k + 1] = (x[2 * k + 1] + 512) >> 10;
		}
	}
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/ReducePeaks (clip to the crest-factor limit, filter back to the
// band, three passes)
static void reduce_peaks(int32_t *x, const layout_t *L, int32_t lim)
{
	for (int pass = 0; pass < 3; pass++) {
		uint64_t sum = 0;
		for (unsigned n = 0; n < N; n++) {
			sum += (uint64_t)((int64_t)x[n] * x[n]);
		}
		int32_t ceil = (int32_t)(((int64_t)ofdm_isqrt64(sum >> 10) * lim) >> 12);
		if (ceil <= 0) {
			return;
		}
		bool clipped = false;
		for (unsigned n = 0; n < N; n++) {
			if (x[n] > ceil) {
				x[n] = ceil;
				clipped = true;
			} else if (x[n] < -ceil) {
				x[n] = -ceil;
				clipped = true;
			}
		}
		if (!clipped) {
			return;
		}
		ofdm_rfft(x);
		band_limit(x, L);
		ofdm_irfft(x);
	}
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/BoundCarrierErrors (pull each carrier's clipping error back
// inside its share of the decision distance)
static void bound_errors(int32_t *x, const int16_t *car, const layout_t *L, int32_t cap_data, int32_t cap_pilot)
{
	ofdm_rfft(x);
	band_limit(x, L);
	unsigned np = 0;
	for (unsigned c = 0; c < L->total; c++) {
		int32_t cap = is_pilot(L, c, &np) ? cap_pilot : cap_data;
		int32_t *b = x + 2 * (FIRST + c);
		int32_t er = b[0] - car[2 * c], ei = b[1] - car[2 * c + 1];
		uint64_t m2 = (uint64_t)((int64_t)er * er + (int64_t)ei * ei);
		if (m2 > (uint64_t)((int64_t)cap * cap)) {
			int32_t m = (int32_t)ofdm_isqrt64(m2);
			b[0] = car[2 * c] + (int32_t)((int64_t)er * cap / m);
			b[1] = car[2 * c + 1] + (int32_t)((int64_t)ei * cap / m);
		}
	}
	ofdm_irfft(x);
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/RenderSymbol and AppendSymbol
static void tx_symbol(pkt_ofdm_tx_t *t, const layout_t *L, int32_t lim, int32_t cap_data, int32_t cap_pilot)
{
	int32_t *x = t->work;
	memset(x, 0, sizeof(t->work));
	for (unsigned c = 0; c < L->total; c++) {
		x[2 * (FIRST + c)] = t->car[2 * c];
		x[2 * (FIRST + c) + 1] = t->car[2 * c + 1];
	}
	ofdm_irfft(x);
	reduce_peaks(x, L, lim);
	if (cap_data) {
		bound_errors(x, t->car, L, cap_data, cap_pilot);
	}
	// pdn's float sample = drive x x / 2^23 (Q12 carriers, our unscaled 1024-point inverse = 2 x its 2048-point one)
	int64_t g = (int64_t)ofdm_drive[L == ACQ ? 0 : 1] * t->amp;
	for (unsigned n = 0; n < N; n++) {
		t->buf[CP + n] = (int16_t)ofdm_sat16((int32_t)((x[n] * g + (1ll << 38)) >> 39));
	}
	memcpy(t->buf, t->buf + N, CP * sizeof(t->buf[0]));
}

static int tx_coded(const pkt_ofdm_tx_t *t, uint32_t p)
{
	if (p >= t->ncoded) {
		return ofdm_pad_bit(p);
	}
	return ofdm_coded_bit(&t->code, t->frame, t->nbits, (uint32_t)(((uint64_t)p * t->binv) % t->ncoded));
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/Render (the burst's symbols in order)
static void tx_render(pkt_ofdm_tx_t *t, unsigned s)
{
	if (s < t->lead_in) {
		memset(t->buf, 0, sizeof(t->buf));
		return;
	}
	unsigned k = s - t->lead_in, bits = t->mode.bits, np = 0;
	int16_t *car = t->car;
	memset(car, 0, sizeof(t->car));
	if (k == 0) {	// sync: the even bins of geometry 0, x sqrt 2
		for (unsigned c = 0; c < ACQ->total; c++) {
			if (!((FIRST + c) & 1u)) {
				car[2 * c] = (int16_t)(ofdm_ref[c] * SQRT2);
			}
		}
		tx_symbol(t, ACQ, peak_limit(bits), 0, 0);
	} else if (k == 1 || (k == 3 && t->mode.geometry)) {	// a reference
		const layout_t *L = k == 1 ? ACQ : &lay[t->mode.geometry];
		for (unsigned c = 0; c < L->total; c++) {
			car[2 * c] = (int16_t)(ofdm_ref[c] * ONE);
		}
		tx_symbol(t, L, peak_limit(bits), 0, 0);
	} else if (k == 2) {	// header, BPSK
		ofdm_code_t hc;
		ofdm_code_init(&hc, 4);
		unsigned d = 0;
		for (unsigned c = 0; c < ACQ->total; c++) {
			if (is_pilot(ACQ, c, &np)) {
				car[2 * c] = (int16_t)(ofdm_ref[c] * ONE);
			} else {
				car[2 * c] = header_bit(&hc, t->hdr, (d++ * HDR_STRIDE) % HDR_CODED) ? ONE : -ONE;
			}
		}
		tx_symbol(t, ACQ, peak_limit(1), error_cap(1), error_cap(1));
	} else {	// payload
		const layout_t *L = &lay[t->mode.geometry];
		unsigned ib = (bits + 1u) / 2u, qb = bits / 2u;
		int32_t a = ofdm_qam_a[bits];
		uint32_t p = (uint32_t)(s - t->pay_from) * L->data * bits;
		for (unsigned c = 0; c < L->total; c++) {
			if (is_pilot(L, c, &np)) {
				car[2 * c] = (int16_t)(ofdm_ref[c] * ONE);
				continue;
			}
			unsigned v = 0;
			for (unsigned j = 0; j < bits; j++) {
				v = (v << 1) | (unsigned)tx_coded(t, p++);
			}
			car[2 * c] = (int16_t)ofdm_level(v >> qb, 1u << ib, a);
			car[2 * c + 1] = (int16_t)(qb ? ofdm_level(v & ((1u << qb) - 1u), 1u << qb, a) : 0);
		}
		tx_symbol(t, L, peak_limit(bits), error_cap(bits), error_cap(1));
	}
}

size_t pkt_ofdm_tx_pcm(pkt_ofdm_tx_t *t, int16_t *out, size_t max)
{
	size_t w = 0;
	while (w < max) {
		if (t->pos >= SYM) {
			if (t->sym >= t->nsym) {
				break;
			}
			tx_render(t, t->sym++);
			t->pos = 0;
		}
		size_t k = SYM - t->pos;
		if (k > max - w) {
			k = max - w;
		}
		memcpy(out + w, t->buf + t->pos, k * sizeof(out[0]));
		t->pos = (uint16_t)(t->pos + k);
		w += k;
	}
	return w;
}

// ---------------------------------------------------------------------------------------------------------------
// Receive

void pkt_ofdm_rx_init(pkt_ofdm_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	r->frame = frame;
	r->ctx = ctx;
}

static inline int32_t smp(const pkt_ofdm_rx_t *r, uint32_t i)
{
	return r->ring[i & RING_MASK];
}

static void rx_resume(pkt_ofdm_rx_t *r, uint32_t pos)
{
	uint32_t lo = r->t - PKT_OFDM_RING + CP;	// the oldest start whose window is still held
	if ((int32_t)(pos - lo) < 0) {
		pos = lo;
	}
	r->state = HUNT;
	r->sums = false;
	r->scan = pos;
}

#define SC_FLOOR	8192	// half-window energy below which nothing is searched (4 counts rms)

static void sc_norm(const pkt_ofdm_rx_t *r, int bits, int64_t *d, int64_t *a, int64_t *b)
{
	int64_t m = r->ea > r->eb ? r->ea : r->eb;
	int s = ofdm_bits64((uint64_t)m) - bits;
	if (s < 0) {
		s = 0;
	}
	*d = r->dot >> s;
	*a = r->ea >> s;
	*b = r->eb >> s;
}

// AGPL-derived: pdn-soundmodem OfdmFmModem.cs/Metric (Schmidl-Cox on the halves, threshold 0.8: dot^2 >= 0.64 a b,
// here each energy on its own 15-bit mantissa so it costs no 64-bit multiply a sample)
static bool sc_hit(const pkt_ofdm_rx_t *r)
{
	if (r->dot <= 0 || r->ea < SC_FLOOR || r->eb < SC_FLOOR) {
		return false;
	}
	int sa = ofdm_bits64((uint64_t)r->ea) - 15, sb = ofdm_bits64((uint64_t)r->eb) - 15;	// both >= -1
	if ((sa + sb) & 1) {
		sa--;	// a keeps 16 bits
	}
	uint32_t a = (uint32_t)(sa >= 0 ? r->ea >> sa : r->ea << -sa);
	uint32_t b = (uint32_t)(sb >= 0 ? r->eb >> sb : r->eb << -sb);
	int sd = (sa + sb) / 2;
	int64_t dv = sd >= 0 ? r->dot >> sd : r->dot << -sd;
	if (dv >= 65536) {
		return true;	// past Cauchy-Schwarz's bound by rounding: the halves are equal
	}
	uint32_t dd = (uint32_t)dv * (uint32_t)dv;
	return dd >= ((a * b) >> 6) * 41u;	// 0.640625
}

static int32_t sc_m2(const pkt_ofdm_rx_t *r)	// metric^2, Q15
{
	if (r->dot <= 0 || r->ea < SC_FLOOR || r->eb < SC_FLOOR) {
		return 0;
	}
	int64_t d, a, b;
	sc_norm(r, 23, &d, &a, &b);
	if (a * b <= 0) {
		return 0;
	}
	int64_t m = ((d * d) << 15) / (a * b);
	return m > 32768 ? 32768 : (int32_t)m;
}

static void rx_search(pkt_ofdm_rx_t *r)
{
	uint32_t a = r->scan + CP, b = a + N / 2;
	if (!r->sums) {
		r->dot = r->ea = r->eb = 0;
		for (uint32_t n = 0; n < N / 2; n++) {
			int32_t x = smp(r, a + n), y = smp(r, b + n);
			r->dot += x * y;
			r->ea += x * x;
			r->eb += y * y;
		}
		r->sums = true;
	} else {
		int32_t left = smp(r, a - 1), mid = smp(r, b - 1), right = smp(r, b + N / 2 - 1);
		int32_t mm = mid * mid;
		r->dot += (int64_t)(mid * right) - mid * left;
		r->ea += (int64_t)mm - left * left;
		r->eb += (int64_t)(right * right) - mm;
	}
	uint32_t pos = r->scan++;
	if (r->state == HUNT) {
		if ((pos & 3u) || !sc_hit(r)) {	// every 4th start: the plateau is a prefix (33 starts) wide
			return;
		}
		r->state = TRACK;
		r->trk_from = pos;
		r->trk_n = 0;
		r->peak = -1;
	}
	int32_t m2 = sc_m2(r);
	r->trk[r->trk_n++] = (uint16_t)(m2 > 65535 ? 65535 : m2);
	if (m2 > r->peak) {
		r->peak = m2;
		r->peak_at = pos;
	}
	if (r->trk_n < PKT_OFDM_TRACK && !(m2 < 16056 && pos - r->peak_at > 48u)) {	// release below 0.7
		return;
	}
	// The plateau (the prefix's worth of starts that see two whole halves): its middle, from where the metric
	// stays within 3 % of its peak. The reference symbol's phase ramp then puts the window exactly (rx_symbol).
	int32_t thr = (int32_t)(((int64_t)r->peak * 61604) >> 16);
	unsigned first = 0, last = 0;
	bool any = false;
	for (unsigned i = 0; i < r->trk_n; i++) {
		if (r->trk[i] >= thr) {
			if (!any) {
				first = i;
				any = true;
			}
			last = i;
		}
	}
	r->base = r->trk_from + (first + last) / 2u;
	r->state = SYMS;
	r->sym = 0;
	r->refined = false;
	r->st.syncs++;
}

static int8_t clamp8(int64_t v)
{
	return (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
}

typedef struct {
	const int8_t *llr;
	const ofdm_code_t *c;
	uint32_t n, b;
} llr_ctx_t;

// Deinterleave (coded bit i sat at (b i) mod n) and depuncture (0 where a bit was not sent)
static void llr_fetch(void *v, uint32_t t, int32_t *l1, int32_t *l2)
{
	const llr_ctx_t *x = v;
	const ofdm_code_t *c = x->c;
	uint32_t q = t / c->period, rem = t - q * c->period;
	*l1 = *l2 = 0;
	for (unsigned j = 0; j < c->kept; j++) {
		if (c->step[j] == rem) {
			uint32_t i = q * c->kept + j;
			int32_t l = i < x->n ? x->llr[(i * x->b) % x->n] : 0;
			if (c->ab[j]) {
				*l2 = l;
			} else {
				*l1 = l;
			}
		}
	}
}

static int shift_for(const ofdm_c32 *h, unsigned n, int bits);

// Payload bins and channel are kept with the channel's largest part just under 2^13: a signed shift
static int32_t bin_scale(int32_t v, int sh)
{
	return sh >= 0 ? v >> sh : v * (1 << -sh);
}

static int bin_shift(const ofdm_c32 *h, unsigned n)
{
	int s = shift_for(h, n, 0) - 13;
	return s < -8 ? -8 : s;
}

static int shift_for(const ofdm_c32 *h, unsigned n, int bits)
{
	int32_t m = 0;
	for (unsigned c = 0; c < n; c++) {
		int32_t a = h[c].re < 0 ? -h[c].re : h[c].re, b = h[c].im < 0 ? -h[c].im : h[c].im;
		m = a > m ? a : m;
		m = b > m ? b : m;
	}
	int s = ofdm_bits64((uint64_t)m) - bits;
	return s > 0 || !bits ? s : 0;
}

// The burst's length in symbols after the header, from what the header says
static uint32_t pay_syms(unsigned geometry, unsigned bits, const ofdm_code_t *c, unsigned len)
{
	static const uint16_t data[3] = {112, 240, 323};
	uint32_t per = (uint32_t)data[geometry] * bits;
	return (ofdm_coded_bits(c, ((uint32_t)len + 2u) * 8u) + per - 1u) / per;
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/ReadHeaderWith (BPSK soft bits, weighted by the channel's power,
// summed over the slots a bit occupies, scaled to a mean magnitude, K=9 Viterbi, CRC) and Equalised (the pilots'
// common phase). Returns 0 for no header, 1 for a burst to read, 2 for one to skip.
static int rx_header(pkt_ofdm_rx_t *r)
{
	const int32_t *x = r->work;
	int sx = 0, sh = shift_for(r->h0, ACQ->total, 15);
	for (unsigned c = 0; c < ACQ->total; c++) {
		int32_t a = x[2 * (FIRST + c)], b = x[2 * (FIRST + c) + 1];
		a = a < 0 ? -a : a;
		b = b < 0 ? -b : b;
		int s = ofdm_bits64((uint64_t)(a > b ? a : b)) - 15;
		sx = s > sx ? s : sx;
	}
	int64_t pr = 0, pi = 0;
	for (unsigned p = 0; p < ACQ->npil; p++) {
		unsigned c = ACQ->pil[p];
		int32_t xr = x[2 * (FIRST + c)] >> sx, xi = x[2 * (FIRST + c) + 1] >> sx;
		int32_t hr = r->h0[c].re >> sh, hi = r->h0[c].im >> sh;
		pr += ofdm_ref[c] * ((int64_t)xr * hr + (int64_t)xi * hi);
		pi += ofdm_ref[c] * ((int64_t)xi * hr - (int64_t)xr * hi);
	}
	int pb = ofdm_bits64((uint64_t)(pr < 0 ? -pr : pr) | (uint64_t)(pi < 0 ? -pi : pi)) - 30;
	if (pb > 0) {
		pr >>= pb;
		pi >>= pb;
	}
	int32_t mag = (int32_t)ofdm_isqrt64((uint64_t)(pr * pr + pi * pi));
	int32_t ur = mag ? (int32_t)(pr * 32767 / mag) : 32767, ui = mag ? (int32_t)(-pi * 32767 / mag) : 0;
	int64_t *soft = r->soft;
	memset(soft, 0, sizeof(r->soft));
	unsigned np = 0, d = 0;
	for (unsigned c = 0; c < ACQ->total; c++) {
		if (is_pilot(ACQ, c, &np)) {
			continue;
		}
		int32_t xr = x[2 * (FIRST + c)] >> sx, xi = x[2 * (FIRST + c) + 1] >> sx;
		int32_t hr = r->h0[c].re >> sh, hi = r->h0[c].im >> sh;
		int64_t a = (int64_t)xr * hr + (int64_t)xi * hi, b = (int64_t)xi * hr - (int64_t)xr * hi;
		soft[(d++ * HDR_STRIDE) % HDR_CODED] += (a * ur - b * ui) >> 15;	// |h|^2 x Re(equalised, turned)
	}
	int64_t mean = 0;
	for (unsigned i = 0; i < HDR_CODED; i++) {
		mean += soft[i] < 0 ? -soft[i] : soft[i];
	}
	mean /= HDR_CODED;
	if (mean <= 0) {
		return 0;
	}
	for (unsigned i = 0; i < HDR_CODED; i++) {
		r->llr[i] = clamp8(-soft[i] * 32 / mean);
	}
	ofdm_code_t hc;
	ofdm_code_init(&hc, 4);
	llr_ctx_t lc = {r->llr, &hc, HDR_CODED, 67};
	uint8_t *h = r->out;
	ofdm_viterbi(&r->vit, &hc, HDR_BITS, llr_fetch, &lc, h);
	uint16_t crc = (uint16_t)(((h[4] & 0x0Fu) << 12) | (h[5] << 4) | (h[6] >> 4));
	h[4] &= 0xF0u;
	if (ofdm_crc16_x25(h, 5) != crc) {
		return 0;
	}
	unsigned geometry = h[0] >> 4, bits = h[0] & 0x0Fu, coding = h[1] >> 4, len = ((h[1] & 0x0Fu) << 8) | h[2];
	ofdm_code_t pc;
	bool known = ofdm_code_init(&pc, coding);
	if (bits < 1 || bits > 8 || (!known && coding != 7) || geometry > 2) {
		return 0;	// pdn refuses these as no header
	}
	r->st.headers++;
	r->geometry = (uint8_t)geometry;
	r->bits = (uint8_t)bits;
	r->coding = (uint8_t)coding;
	r->len = (uint16_t)len;
	r->pay_from = (uint8_t)(3u + (geometry ? 1u : 0u));
	if (!known) {
		r->nsym = 0;	// LDPC: the length is not worked out here
		return 2;
	}
	uint32_t ns = pay_syms(geometry, bits, &pc, len);
	r->nsym = (uint16_t)(ns > 0xFFFFu ? 0xFFFFu : ns);
	bool fits = geometry <= 1 && bits_ok(bits) && len <= PKT_OFDM_MAX_PAYLOAD && ns <= PKT_OFDM_RX_SYMS &&
		    ofdm_coded_bits(&pc, ((uint32_t)len + 2u) * 8u) <= PKT_OFDM_RX_LLR;
	return fits ? 1 : 2;
}

// --- Payload ---

static inline void eq_at(const pkt_ofdm_rx_t *r, unsigned s, unsigned c, uint32_t ph, int32_t *zr, int32_t *zi)
{
	int32_t xr = r->bins[s][2 * c], xi = r->bins[s][2 * c + 1];
	int32_t gr = r->g[c].re, gi = r->g[c].im;
	int32_t ar = ((xr * gr) >> 1) - ((xi * gi) >> 1), ai = ((xr * gi) >> 1) + ((xi * gr) >> 1);
	ar >>= 12;	// x conj(h) 2^25 / |h|^2 >> 13: Q12
	ai >>= 12;
	int32_t co, si;
	ofdm_cossin(ph, &co, &si);
	*zr = ofdm_mulq15(ar, co) - ofdm_mulq15(ai, si);
	*zi = ofdm_mulq15(ar, si) + ofdm_mulq15(ai, co);
}

static int32_t slice(int32_t y, unsigned m, int32_t a)	// nearest level of 2^m, Q12
{
	if (!m) {
		return 0;
	}
	int32_t levels = 1 << m, t = y + levels * a, l = t < 0 ? 0 : t / (2 * a);
	if (l > levels - 1) {
		l = levels - 1;
	}
	return (2 * l - (levels - 1)) * a;
}

// The point a carrier was meant to be (pilots known, data decided)
static inline void decide(const pkt_ofdm_rx_t *r, bool pilot, unsigned c, int32_t zr, int32_t zi, int32_t *xr, int32_t *xi)
{
	if (pilot) {
		*xr = ofdm_ref[c] * ONE;
		*xi = 0;
	} else {
		int32_t a = ofdm_qam_a[r->bits];
		*xr = slice(zr, (r->bits + 1u) / 2u, a);
		*xi = slice(zi, r->bits / 2u, a);
	}
}

static void set_channel(pkt_ofdm_rx_t *r, const layout_t *L, const ofdm_c32 *h)
{
	for (unsigned c = 0; c < L->total; c++) {
		r->hs[c].re = bin_scale(h[c].re, r->bin_sh);
		r->hs[c].im = bin_scale(h[c].im, r->bin_sh);
	}
}

// The channel's inverse (conj(h) 2^25 / |h|^2, within 15 bits: the bins sit near 2^12 so only a carrier faded
// 18 dB under the strongest saturates) and its power as carrier weights (Q8, mean 1)
static void channel_inverse(pkt_ofdm_rx_t *r, const layout_t *L)
{
	int64_t mean = 0;
	for (unsigned c = 0; c < L->total; c++) {
		int64_t p = (int64_t)r->hs[c].re * r->hs[c].re + (int64_t)r->hs[c].im * r->hs[c].im;
		mean += p;
		if (p <= 0) {
			r->g[c].re = r->g[c].im = 0;
		} else {
			int64_t gr = (int64_t)r->hs[c].re * (1 << 25) / p, gi = -(int64_t)r->hs[c].im * (1 << 25) / p;
			r->g[c].re = (int32_t)(gr > 32767 ? 32767 : gr < -32767 ? -32767 : gr);
			r->g[c].im = (int32_t)(gi > 32767 ? 32767 : gi < -32767 ? -32767 : gi);
		}
	}
	mean /= L->total;
	for (unsigned c = 0; c < L->total; c++) {
		int64_t p = (int64_t)r->hs[c].re * r->hs[c].re + (int64_t)r->hs[c].im * r->hs[c].im;
		int64_t w = mean > 0 ? (p * 256) / mean : 256;
		r->wq[c] = (uint16_t)(w > 25600 ? 25600 : w < 1 ? 1 : w);
	}
}

static inline int32_t elapsed(const pkt_ofdm_rx_t *r, unsigned s)	// symbols from the payload's reference
{
	return (int32_t)s + (r->geometry ? 1 : 2);
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.ClockTracking.cs/MeasureDelay (decision directed, weighted least
// squares of each carrier's phase against its bin, through the origin; carriers widening pass by pass)
static int32_t measure_delay(const pkt_ofdm_rx_t *r, const layout_t *L, unsigned s, int32_t delay, int pass)
{
	unsigned lim = L->total >> (2 - pass);
	lim = lim < 16 ? 16 : lim;
	uint32_t step = (uint32_t)delay * 64u, ph = step * FIRST;
	int64_t num = 0, den = 0;
	unsigned np = 0;
	for (unsigned c = 0; c < lim; c++, ph += step) {
		bool pilot = is_pilot(L, c, &np);
		int32_t zr, zi, xr, xi;
		eq_at(r, s, c, ph, &zr, &zi);
		decide(r, pilot, c, zr, zi, &xr, &xi);
		zr = zr > 16383 ? 16383 : zr < -16383 ? -16383 : zr;
		zi = zi > 16383 ? 16383 : zi < -16383 ? -16383 : zi;
		int32_t agree = zr * xr + zi * xi;	// Q24, within 2^30
		if (agree <= 0) {
			continue;
		}
		int32_t turned = zi * xr - zr * xi;
		int32_t th = ofdm_atan2(turned, agree) >> 12;	// Q20 turns
		int32_t w = (r->wq[c] * ((xr * xr + xi * xi) >> 16)) >> 8;
		int32_t k = (int32_t)(FIRST + c);
		num += (int64_t)(w * k) * th;
		den += (int64_t)(w * k) * k;
	}
	return den > 0 ? (int32_t)(-(num * 64) / den) : 0;
}

// Returns the clock offset (ppm, the sender's against ours: positive = its clock fast, so its symbols come early
// and the window drifts late) as the least squares slope of the delays, the reference counted at 0
static int32_t track(pkt_ofdm_rx_t *r, const layout_t *L)
{
	int32_t prev = 0, rate = 0, prev_el = 0;
	int64_t sx = 0, sy = 0, sxx = 0, sxy = 0;
	for (unsigned s = 0; s < r->nsym; s++) {
		int32_t el = elapsed(r, s), d = prev + rate * (el - prev_el);
		for (int pass = 0; pass < 3; pass++) {
			d += measure_delay(r, L, s, d, pass);
		}
		rate = (rate + (d - prev) / (el - prev_el)) / 2;
		prev = d;
		prev_el = el;
		r->delay[s] = d;
		sx += el;
		sy += d;
		sxx += (int64_t)el * el;
		sxy += (int64_t)el * d;
	}
	int64_t n = r->nsym + 1, den = n * sxx - sx * sx;	// + the reference at (0, 0)
	if (den <= 0) {
		return 0;
	}
	int64_t slope = (n * sxy - sx * sy) * 65536 / den;	// Q32 samples a symbol
	return (int32_t)(-slope * 1000000 / ((int64_t)SYM << 32));
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.ClockTracking.cs/RefineChannel (decision directed over the burst,
// tapered across +-4 carriers, the original estimate counted as one more observation)
static void refine(pkt_ofdm_rx_t *r, const layout_t *L)
{
	int32_t *rre = r->work, *rim = r->work + PKT_OFDM_G1, *pw = r->work + 2 * PKT_OFDM_G1;
	memset(r->work, 0, 3 * PKT_OFDM_G1 * sizeof(int32_t));
	for (unsigned s = 0; s < r->nsym; s++) {
		uint32_t step = (uint32_t)r->delay[s] * 64u, ph = step * FIRST;
		unsigned np = 0;
		for (unsigned c = 0; c < L->total; c++, ph += step) {
			bool pilot = is_pilot(L, c, &np);
			int32_t zr, zi, xr, xi;
			eq_at(r, s, c, ph, &zr, &zi);
			decide(r, pilot, c, zr, zi, &xr, &xi);
			rre[c] += (int32_t)(((int64_t)zr * xr + (int64_t)zi * xi) >> 4);	// Q20
			rim[c] += (int32_t)(((int64_t)zi * xr - (int64_t)zr * xi) >> 4);
			pw[c] += (int32_t)(((int64_t)xr * xr + (int64_t)xi * xi) >> 4);
		}
	}
	const int64_t one = 1 << 20;
	for (int c = 0; c < (int)L->total; c++) {
		int64_t re = 0, im = 0, tot = 0;
		for (int k = c - 4; k <= c + 4; k++) {
			if (k < 0 || k >= (int)L->total) {
				continue;
			}
			int64_t taper = 5 - (k > c ? k - c : c - k);
			re += taper * (rre[k] + one);
			im += taper * rim[k];
			tot += taper * (pw[k] + one);
		}
		int64_t hr = r->hs[c].re, hi = r->hs[c].im;
		r->hs[c].re = (int32_t)((hr * re - hi * im) / tot);
		r->hs[c].im = (int32_t)((hr * im + hi * re) / tot);
	}
	channel_inverse(r, L);
}

static int32_t median17(int32_t *v, int n)
{
	for (int i = 1; i < n; i++) {
		int32_t x = v[i];
		int j = i;
		for (; j > 0 && v[j - 1] > x; j--) {
			v[j] = v[j - 1];
		}
		v[j] = x;
	}
	return v[n / 2];
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.ClockTracking.cs/NoiseWeights (each carrier's decision error,
// median over +-8 carriers unless it stands 4x clear, inverted to weights of mean 1 within 0.01..100); also the
// burst's mean decision SNR
static void noise_weights(pkt_ofdm_rx_t *r, const layout_t *L)
{
	int32_t *err = r->work;
	uint32_t *inv = (uint32_t *)r->work + PKT_OFDM_G1;
	memset(err, 0, PKT_OFDM_G1 * sizeof(int32_t));
	int64_t sig = 0, noise = 0;
	for (unsigned s = 0; s < r->nsym; s++) {
		uint32_t step = (uint32_t)r->delay[s] * 64u, ph = step * FIRST;
		unsigned np = 0;
		for (unsigned c = 0; c < L->total; c++, ph += step) {
			bool pilot = is_pilot(L, c, &np);
			int32_t zr, zi, xr, xi;
			eq_at(r, s, c, ph, &zr, &zi);
			decide(r, pilot, c, zr, zi, &xr, &xi);
			int64_t er = zr - xr, ei = zi - xi, e = (er * er + ei * ei) >> 4;
			err[c] += (int32_t)(e > (1 << 26) ? (1 << 26) : e);
			noise += e;
			sig += ((int64_t)xr * xr + (int64_t)xi * xi) >> 4;
		}
	}
	int64_t mean = 0;
	for (int c = 0; c < (int)L->total; c++) {
		int32_t run[17];
		int n = 0;
		for (int k = c - 8; k <= c + 8; k++) {
			if (k >= 0 && k < (int)L->total) {
				run[n++] = err[k];
			}
		}
		int32_t level = median17(run, n);
		if (err[c] > 4 * level) {
			level = err[c];
		}
		level = level < 17 ? 17 : level;
		inv[c] = (uint32_t)((1ull << 36) / (uint32_t)level);
		mean += inv[c];
	}
	mean /= L->total;
	for (unsigned c = 0; c < L->total; c++) {
		int64_t w = mean > 0 ? ((int64_t)inv[c] * 256) / mean : 256;
		r->wq[c] = (uint16_t)(w > 25600 ? 25600 : w < 3 ? 3 : w);
	}
	if (noise > 0 && sig > 0) {	// 10 log10(sig / noise) from a fractional log2
		uint64_t q = (uint64_t)((sig << 8) / noise) + 1u;
		int e = ofdm_bits64(q) - 1;
		int32_t l2 = e * 256 + (int32_t)(((q << 8) >> e) & 0xFFu) - 8 * 256;
		r->st.snr_db = (l2 * 771) >> 16;
	}
}

// Max-log LLRs (distance to the nearest 1 less the nearest 0, Q24) for the m bits of one axis, MSB first
static void axis_llr(int32_t y, unsigned m, int32_t a, int32_t *out)
{
	int32_t min0[4], min1[4];
	unsigned levels = 1u << m;
	for (unsigned j = 0; j < m; j++) {
		min0[j] = min1[j] = INT32_MAX;
	}
	for (unsigned l = 0; l < levels; l++) {
		int32_t e = y - ((int32_t)(2 * l) - (int32_t)(levels - 1)) * a;
		int32_t d = (int32_t)(((int64_t)e * e) >> 2);	// Q22, room for the outliers
		unsigned g = l ^ (l >> 1);
		for (unsigned j = 0; j < m; j++) {
			if ((g >> (m - 1 - j)) & 1u) {
				min1[j] = d < min1[j] ? d : min1[j];
			} else {
				min0[j] = d < min0[j] ? d : min0[j];
			}
		}
	}
	for (unsigned j = 0; j < m; j++) {
		out[j] = min1[j] - min0[j];
	}
}

// AGPL-derived: pdn-soundmodem OfdmFmConstellation.cs/SoftBits and OfdmFmBurstCodec.cs/DecodeBody's Decoded
// (soft bits weighted per carrier, deinterleaved and decoded, descrambled, CRC checked)
static bool rx_read(pkt_ofdm_rx_t *r, const layout_t *L, const ofdm_code_t *code, uint32_t ncoded, uint32_t b)
{
	unsigned bits = r->bits, ib = (bits + 1u) / 2u, qb = bits / 2u;
	int32_t a = ofdm_qam_a[bits];
	uint64_t dmin2 = (uint64_t)a * a;	// (2 a)^2 in the Q22 of axis_llr
	int64_t rk = (int64_t)((20ull << 40) / (dmin2 * 256u));	// d_min^2 at weight 1 -> 20, Q8 more
	uint32_t p = 0;
	for (unsigned s = 0; s < r->nsym && p < ncoded; s++) {
		uint32_t step = (uint32_t)r->delay[s] * 64u, ph = step * FIRST;
		unsigned np = 0;
		for (unsigned c = 0; c < L->total; c++, ph += step) {
			if (is_pilot(L, c, &np)) {
				continue;
			}
			// llr = (l >> 8) f >> 24 in 32 bits: f = weight x rk >> 8, and anything past 127 saturates first
			int64_t f64 = ((int64_t)r->wq[c] * rk) >> 16;
			int32_t f = (int32_t)(f64 > 0x7FFFFFF ? 0x7FFFFFF : f64 < 1 ? 1 : f64), lim = (127 << 16) / f;
			int32_t zr, zi, l[8];
			eq_at(r, s, c, ph, &zr, &zi);
			zr = zr > 3 * ONE ? 3 * ONE : zr < -3 * ONE ? -3 * ONE : zr;
			zi = zi > 3 * ONE ? 3 * ONE : zi < -3 * ONE ? -3 * ONE : zi;
			axis_llr(zr, ib, a, l);
			axis_llr(zi, qb, a, l + ib);
			for (unsigned j = 0; j < bits; j++, p++) {
				if (p < ncoded) {
					int32_t t = l[j] >> 8;
					r->llr[p] = t >= lim ? 127 : t <= -lim ? -127 : clamp8((t * f) >> 16);
				}
			}
		}
	}
	uint32_t nbits = ((uint32_t)r->len + 2u) * 8u;
	if (code->k) {
		llr_ctx_t lc = {r->llr, code, ncoded, b};
		ofdm_viterbi(&r->vit, code, nbits, llr_fetch, &lc, r->out);
	} else {
		memset(r->out, 0, (nbits + 7u) / 8u);
		for (uint32_t i = 0; i < nbits; i++) {
			if (r->llr[(i * b) % ncoded] < 0) {
				r->out[i >> 3] |= (uint8_t)(0x80u >> (i & 7u));
			}
		}
	}
	ofdm_scramble(r->out, (size_t)r->len + 2u);
	uint16_t crc = (uint16_t)(r->out[r->len] | (r->out[r->len + 1u] << 8));
	return ofdm_crc16_x25(r->out, r->len) == crc;
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/DecodeBody (the readings tried in turn: tracked with the
// refined channel and noise weights, then power weights, then the reference channel alone)
static void rx_decode(pkt_ofdm_rx_t *r)
{
	const layout_t *L = &lay[r->geometry];
	ofdm_code_t code;
	ofdm_code_init(&code, r->coding);
	uint32_t ncoded = ofdm_coded_bits(&code, ((uint32_t)r->len + 2u) * 8u), b = ofdm_gp_b(ncoded);
	const ofdm_c32 *h = r->geometry ? r->h1 : r->h0;
	set_channel(r, L, h);
	channel_inverse(r, L);
	r->st.ppm = track(r, L);
	refine(r, L);
	noise_weights(r, L);
	bool ok = rx_read(r, L, &code, ncoded, b);
	if (!ok) {
		channel_inverse(r, L);	// power weights
		ok = rx_read(r, L, &code, ncoded, b);
		if (!ok) {
			set_channel(r, L, h);
			channel_inverse(r, L);
			ok = rx_read(r, L, &code, ncoded, b);
		}
		r->st.retries += ok;
	}
	if (!ok) {
		r->st.crc_fail++;
		return;
	}
	r->st.frames++;
	if (r->frame) {
		r->frame(r->out, r->len, r->ctx);
	}
}

static void rx_symbol(pkt_ofdm_rx_t *r)
{
	int32_t *x = r->work;
	uint32_t w = r->base + (uint32_t)r->sym * SYM + CP;
	for (uint32_t n = 0; n < N; n++) {
		x[n] = smp(r, w + n);
	}
	ofdm_rfft(x);
	uint32_t after_plateau = r->trk_from + r->trk_n;
	if (r->sym == 0) {
		// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/NoiseVariance (the sync symbol's empty bins)
		int64_t pe = 0, po = 0, pu = 0;
		for (unsigned k = FIRST; k < FIRST + PKT_OFDM_G1; k++) {
			int64_t p = (int64_t)x[2 * k] * x[2 * k] + (int64_t)x[2 * k + 1] * x[2 * k + 1];
			if (k >= FIRST + PKT_OFDM_G0) {
				pu += p;
			} else if (k & 1u) {
				po += p;
			} else {
				pe += p;
			}
		}
		if (pe <= 2 * po) {	// not a sync symbol: its power belongs on the even bins
			rx_resume(r, after_plateau);
			return;
		}
		r->noise0 = po / 58;
		r->noise1 = (po + pu) / (58 + PKT_OFDM_G1 - PKT_OFDM_G0);
		r->sym = 1;
		return;
	}
	if (r->sym == 1) {
		// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/ChannelEstimate
		for (unsigned c = 0; c < PKT_OFDM_G0; c++) {
			r->h0[c].re = x[2 * (FIRST + c)] * ofdm_ref[c];
			r->h0[c].im = x[2 * (FIRST + c) + 1] * ofdm_ref[c];
		}
		if (!r->refined) {
			// The estimate's phase ramp is where the window sits: put it half the prefix early
			r->refined = true;
			int32_t early = (int32_t)(-(int64_t)ofdm_slope(r->h0, PKT_OFDM_G0) * N / 65536);	// Q16 samples
			int32_t shift = (early + 32768) / 65536 - (int32_t)(CP / 2u);
			shift = shift > (int32_t)CP ? (int32_t)CP : shift < -(int32_t)CP ? -(int32_t)CP : shift;
			if (shift) {
				r->base += (uint32_t)shift;
				return;	// read it again there
			}
		}
		ofdm_denoise(r->h0, PKT_OFDM_G0, r->noise0, (ofdm_c32 *)r->work);
		r->sym = 2;
		return;
	}
	if (r->sym == 2) {
		int got = rx_header(r);
		if (!got) {
			rx_resume(r, after_plateau);
			return;
		}
		if (got == 2) {
			uint32_t end = r->base + ((uint32_t)r->pay_from + r->nsym) * SYM;
			r->st.skipped++;
			rx_resume(r, r->nsym ? end - 2u * CP : r->t - CP - N);
			return;
		}
		if (!r->geometry) {
			r->bin_sh = (int8_t)bin_shift(r->h0, PKT_OFDM_G0);
		}
		r->sym = 3;
		return;
	}
	if (r->sym == 3 && r->geometry) {
		for (unsigned c = 0; c < PKT_OFDM_G1; c++) {
			r->h1[c].re = x[2 * (FIRST + c)] * ofdm_ref[c];
			r->h1[c].im = x[2 * (FIRST + c) + 1] * ofdm_ref[c];
		}
		ofdm_denoise(r->h1, PKT_OFDM_G1, r->noise1, (ofdm_c32 *)r->work);
		r->bin_sh = (int8_t)bin_shift(r->h1, PKT_OFDM_G1);
		r->sym = 4;
		return;
	}
	unsigned k = r->sym - r->pay_from, total = lay[r->geometry].total;
	for (unsigned c = 0; c < total; c++) {
		r->bins[k][2 * c] = (int16_t)ofdm_sat16(bin_scale(x[2 * (FIRST + c)], r->bin_sh));
		r->bins[k][2 * c + 1] = (int16_t)ofdm_sat16(bin_scale(x[2 * (FIRST + c) + 1], r->bin_sh));
	}
	if (k + 1u < r->nsym) {
		r->sym++;
		return;
	}
	rx_decode(r);
	rx_resume(r, r->base + ((uint32_t)r->sym + 1u) * SYM - 2u * CP);
}

static void rx_run(pkt_ofdm_rx_t *r)
{
	for (;;) {
		if (r->state != SYMS) {
			if ((int32_t)(r->t - (r->scan + CP + N)) < 0) {
				return;
			}
			rx_search(r);
		} else {
			uint32_t need = r->base + (uint32_t)r->sym * SYM + CP + N + (r->sym == 1 && !r->refined ? CP : 0u);
			if ((int32_t)(r->t - need) < 0) {
				return;
			}
			rx_symbol(r);
		}
	}
}

void pkt_ofdm_rx(pkt_ofdm_rx_t *r, const int16_t *s, size_t n)
{
	while (n) {
		size_t k = n < 256u ? n : 256u;
		for (size_t i = 0; i < k; i++) {
			int32_t x = s[i];
			r->dc_y += (x - r->dc_x) * 256 - (r->dc_y >> 8);	// DC blocker, ~15 Hz
			r->dc_x = x;
			r->ring[r->t++ & RING_MASK] = (int16_t)ofdm_sat16((r->dc_y + 128) >> 8);
		}
		s += k;
		n -= k;
		rx_run(r);
	}
}
