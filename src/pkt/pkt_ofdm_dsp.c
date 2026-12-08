// OFDM-FM building blocks (pkt_ofdm_dsp.h). Fixed point; the tables come from tools/gen_ofdm_tables.py.
#include "pkt_ofdm_dsp.h"

#include <string.h>

#include "pkt_ofdm_tables.h"

int ofdm_bits64(uint64_t v)
{
	uint32_t hi = (uint32_t)(v >> 32), lo = (uint32_t)v;
	return hi ? 64 - __builtin_clz(hi) : lo ? 32 - __builtin_clz(lo) : 0;	// ff1 on the CK803
}

uint32_t ofdm_isqrt64(uint64_t v)
{
	uint64_t r = 0, bit = 1ull << ((ofdm_bits64(v) + 1) & ~1);
	while (bit > v) {
		bit >>= 2;
	}
	while (bit) {
		if (v >= r + bit) {
			v -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
		bit >>= 2;
	}
	return (uint32_t)r;
}

static inline int32_t cos_turn(uint32_t ph)
{
	uint32_t i = ph >> 22, f = (ph >> 7) & 0x7FFFu;
	int32_t a = ofdm_cos[i], b = ofdm_cos[(i + 1u) & 1023u];
	return a + (int32_t)(((b - a) * (int32_t)f) >> 15);
}

void ofdm_cossin(uint32_t ph, int32_t *c, int32_t *s)
{
	*c = cos_turn(ph);
	*s = cos_turn(ph - 0x40000000u);
}

int32_t ofdm_atan2(int64_t y, int64_t x)
{
	if (!x && !y) {
		return 0;
	}
	uint64_t ax = x < 0 ? (uint64_t)-x : (uint64_t)x, ay = y < 0 ? (uint64_t)-y : (uint64_t)y;
	int b = ofdm_bits64(ax > ay ? ax : ay);
	if (b > 16) {
		ax >>= b - 16;
		ay >>= b - 16;
	}
	bool swap = ay > ax;
	uint32_t z = swap ? ((uint32_t)ax << 15) / (uint32_t)ay : ((uint32_t)ay << 15) / (uint32_t)ax;	// Q15, 0..1
	// atan(z) = pi/4 z + z (1 - z)(0.2447 + 0.0663 z) radians (within 0.0015), here in turns: 2^32 a cycle
	int32_t r = 167268000 + (int32_t)(1383u * z);	// 0.038945 + 0.010552 z turns, Q32 (45320000 / 32768)
	int32_t q = (int32_t)((z * (32768u - z)) >> 15);	// z (1 - z), Q15
	int64_t t = ((int64_t)z << 14) + ofdm_mulq15(r, q);
	if (swap) {
		t = 0x40000000ll - t;
	}
	if (x < 0) {
		t = 0x80000000ll - t;
	}
	if (y < 0) {
		t = -t;
	}
	return (int32_t)(uint32_t)t;
}

// --- FFT ---

// AGPL-derived: pdn-soundmodem RealFft.cs/Transform (radix-2, in place; here fixed point, 512 complex points)
static void cfft512(int32_t *x, bool inverse)
{
	for (unsigned i = 1, j = 0; i < OFDM_HALF; i++) {
		unsigned bit = OFDM_HALF >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			int32_t t = x[2 * i];
			x[2 * i] = x[2 * j];
			x[2 * j] = t;
			t = x[2 * i + 1];
			x[2 * i + 1] = x[2 * j + 1];
			x[2 * j + 1] = t;
		}
	}
	for (unsigned len = 2; len <= OFDM_HALF; len <<= 1) {
		unsigned half = len >> 1, step = OFDM_N / len;
		for (unsigned i = 0; i < OFDM_HALF; i += len) {	// k = 0: a multiply by one
			int32_t *a = x + 2 * i, *b = a + 2 * half;
			int32_t tr = b[0], ti = b[1];
			b[0] = a[0] - tr;
			b[1] = a[1] - ti;
			a[0] += tr;
			a[1] += ti;
		}
		for (unsigned k = 1; k < half; k++) {
			int32_t wr = ofdm_cos[k * step], wi = -ofdm_cos[(k * step - 256u) & 1023u];	// e^(-j 2 pi k / len)
			if (inverse) {
				wi = -wi;
			}
			for (unsigned i = k; i < OFDM_HALF; i += len) {
				int32_t *a = x + 2 * i, *b = a + 2 * half;
				int32_t tr = ofdm_mulq15(b[0], wr) - ofdm_mulq15(b[1], wi);
				int32_t ti = ofdm_mulq15(b[1], wr) + ofdm_mulq15(b[0], wi);
				b[0] = a[0] - tr;
				b[1] = a[1] - ti;
				a[0] += tr;
				a[1] += ti;
			}
		}
	}
}

// AGPL-derived: pdn-soundmodem RealFft.cs/ToBins (here the half-size complex transform and its split)
void ofdm_rfft(int32_t *x)
{
	cfft512(x, false);
	int32_t zr = x[0], zi = x[1];
	x[0] = zr + zi;
	x[1] = 0;
	x[OFDM_HALF + 1] = -x[OFDM_HALF + 1];	// bin 256
	for (unsigned k = 1; k < OFDM_HALF / 2; k++) {
		unsigned m = OFDM_HALF - k;
		int32_t nr = x[2 * m], ni = -x[2 * m + 1];
		zr = x[2 * k];
		zi = x[2 * k + 1];
		int32_t ar = zr + nr, ai = zi + ni;	// 2 E
		int32_t orr = zi - ni, oi = nr - zr;	// 2 O = (Z - conj Z[m]) / j
		int32_t c = ofdm_cos[k], s = ofdm_cos[(k - 256u) & 1023u];
		int32_t tr = ofdm_mulq15(orr, c) + ofdm_mulq15(oi, s);	// 2 W^k O
		int32_t ti = ofdm_mulq15(oi, c) - ofdm_mulq15(orr, s);
		x[2 * k] = (ar + tr) >> 1;
		x[2 * k + 1] = (ai + ti) >> 1;
		x[2 * m] = (ar - tr) >> 1;
		x[2 * m + 1] = -((ai - ti) >> 1);
	}
}

// AGPL-derived: pdn-soundmodem RealFft.cs/ToTimeDomain (hermitian mirror, DC and Nyquist empty; unscaled here)
void ofdm_irfft(int32_t *x)
{
	x[0] = x[1] = 0;
	x[OFDM_HALF] *= 2;
	x[OFDM_HALF + 1] *= -2;
	for (unsigned k = 1; k < OFDM_HALF / 2; k++) {
		unsigned m = OFDM_HALF - k;
		int32_t xr = x[2 * k], xi = x[2 * k + 1], yr = x[2 * m], yi = -x[2 * m + 1];
		int32_t er = xr + yr, ei = xi + yi, dr = xr - yr, di = xi - yi;
		int32_t c = ofdm_cos[k], s = ofdm_cos[(k - 256u) & 1023u];	// W^-k = c + j s
		int32_t orr = ofdm_mulq15(dr, c) - ofdm_mulq15(di, s);
		int32_t oi = ofdm_mulq15(dr, s) + ofdm_mulq15(di, c);
		x[2 * k] = er - oi;
		x[2 * k + 1] = ei + orr;
		x[2 * m] = er + oi;
		x[2 * m + 1] = orr - ei;
	}
	cfft512(x, true);
}

// --- Framing ---

uint16_t ofdm_crc16_x25(const uint8_t *p, size_t n)
{
	uint16_t crc = 0xFFFFu;
	while (n--) {
		crc ^= *p++;
		for (int i = 0; i < 8; i++) {
			crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0x8408u) : (uint16_t)(crc >> 1);
		}
	}
	return (uint16_t)(crc ^ 0xFFFFu);
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/Scramble
void ofdm_scramble(uint8_t *p, size_t n)
{
	uint16_t st = 0x1FFu;
	for (size_t i = 0; i < n; i++) {
		uint8_t mask = 0;
		for (int b = 0; b < 8; b++) {
			unsigned bit = ((st >> 8) ^ (st >> 4)) & 1u;
			st = (uint16_t)(((st << 1) | bit) & 0x1FFu);
			mask = (uint8_t)((mask << 1) | bit);
		}
		p[i] ^= mask;
	}
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/PadBit
int ofdm_pad_bit(uint32_t position)
{
	uint32_t x = position * 2654435761u;
	x ^= x >> 15;
	x *= 2246822519u;
	x ^= x >> 13;
	return (int)(x & 1u);
}

// --- Coding ---

static inline int parity(uint32_t v)
{
	v ^= v >> 16;
	v ^= v >> 8;
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return (int)(v & 1u);
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/_codingById and OfdmFmCoding.cs/Puncture
bool ofdm_code_init(ofdm_code_t *c, unsigned id)
{
	static const uint8_t kk[10] = {0, 7, 7, 7, 9, 9, 9, 0, 7, 7};
	static const uint8_t rate[10] = {0, 0, 1, 2, 0, 1, 2, 0, 3, 4};	// 1/2, 2/3, 3/4, 5/6, 7/8
	static const uint8_t len[5] = {1, 2, 3, 5, 7};
	static const uint8_t pa[5][7] = {{1}, {1, 1}, {1, 0, 1}, {1, 0, 1, 0, 1}, {1, 1, 1, 1, 0, 1, 0}};
	static const uint8_t pb[5][7] = {{1}, {1, 0}, {1, 1, 0}, {1, 1, 0, 1, 0}, {1, 0, 0, 0, 1, 0, 1}};
	memset(c, 0, sizeof(*c));
	if (id > 9 || id == 7) {
		return false;
	}
	if (id == 0) {
		c->period = 1;
		c->kept = 1;
		return true;
	}
	unsigned r = rate[id], j = 0;
	c->k = kk[id];
	c->period = len[r];
	for (unsigned p = 0; p < len[r]; p++) {
		if (pa[r][p]) {
			c->step[j] = (uint8_t)p;
			c->ab[j++] = 0;
		}
		if (pb[r][p]) {
			c->step[j] = (uint8_t)p;
			c->ab[j++] = 1;
		}
	}
	c->kept = (uint8_t)j;
	c->t1 = c->k == 7 ? 0x5Bu : 0x171u;	// M0LTE.Fec ConvolutionalCode.K7 (0o133, 0o171) and K9
	c->t2 = c->k == 7 ? 0x79u : 0x1EBu;
	return true;
}

// AGPL-derived: pdn-soundmodem OfdmFmCoding.cs/CodedBits
uint32_t ofdm_coded_bits(const ofdm_code_t *c, uint32_t nbits)
{
	uint32_t whole = nbits / c->period, rem = nbits % c->period, extra = 0;
	for (unsigned j = 0; j < c->kept; j++) {
		extra += c->step[j] < rem;
	}
	return whole * c->kept + extra;
}

static inline unsigned bit_at(const uint8_t *bits, uint32_t i)
{
	return (bits[i >> 3] >> (7 - (i & 7))) & 1u;
}

// AGPL-derived: M0LTE.Fec TailBitingEncoder.cs/Encode, with OfdmFmCoding.cs/Encode's puncturing (one bit at a time)
int ofdm_coded_bit(const ofdm_code_t *c, const uint8_t *bits, uint32_t nbits, uint32_t i)
{
	uint32_t q = i / c->kept, j = i % c->kept;
	uint32_t o = q * c->period + c->step[j];
	if (!c->k) {
		return (int)bit_at(bits, o);
	}
	// The register at output o holds info bits o .. o + K - 1 (mod n), the oldest in the top bit
	uint32_t v = 0, at = o;
	for (unsigned b = 0; b < c->k; b++) {
		v = (v << 1) | bit_at(bits, at);
		if (++at == nbits) {
			at = 0;
		}
	}
	return parity(v & (c->ab[j] ? c->t2 : c->t1));
}

static bool is_prime(uint32_t x)
{
	if (x < 4) {
		return true;	// pdn's trial division calls 1, 2 and 3 prime
	}
	if (!(x & 1u)) {
		return false;
	}
	for (uint32_t i = 3; i * i <= x; i += 2) {
		if (x % i == 0) {
			return false;
		}
	}
	return true;
}

// AGPL-derived: M0LTE.Fec GpInterleaver.cs/ChooseB: NextPrime(floor(n / 1.62)), the floor as IEEE double
// division gives it (tools/gen_ofdm_tables.py checks the rule for every n up to 140000)
uint32_t ofdm_gp_b(uint32_t n)
{
	uint32_t m = (uint32_t)(((uint64_t)n * 50u) / 81u);
	if (n % 81u == 0 && m > 1) {
		int e = ofdm_bits64(m - 1u) - 1;
		if (e < (int)(sizeof(ofdm_gp_thr) / sizeof(ofdm_gp_thr[0])) && m >= ofdm_gp_thr[e]) {
			m--;
		}
	}
	for (uint32_t x = m + 1u;; x++) {
		if (is_prime(x)) {
			return x;
		}
	}
}

uint32_t ofdm_inv_mod(uint32_t a, uint32_t n)
{
	int64_t t = 0, nt = 1, r = n, nr = a % n;
	while (nr) {
		int64_t q = r / nr, x = t - q * nt;
		t = nt;
		nt = x;
		x = r - q * nr;
		r = nr;
		nr = x;
	}
	return (uint32_t)(t < 0 ? t + n : t);
}

// --- Viterbi ---

#define VIT_DEPTH	96
#define VIT_BLOCK	64

static inline unsigned vit_prev(const ofdm_vit_t *v, unsigned k, uint32_t x, unsigned state)
{
	unsigned d = (v->dec[x % OFDM_VIT_RING][state >> 5] >> (state & 31u)) & 1u;
	return (state | (d << (k - 1))) >> 1;
}

static inline void vit_out(unsigned k, uint32_t x, uint32_t w, uint32_t n, unsigned state, uint8_t *out)
{
	if (x >= w && x < w + n) {
		uint32_t i = (x - w + k - 1) % n;
		if (state & 1u) {
			out[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
		} else {
			out[i >> 3] &= (uint8_t)~(0x80u >> (i & 7));
		}
	}
}

static unsigned vit_best(const int32_t *m, unsigned states)
{
	unsigned best = 0;
	for (unsigned s = 1; s < states; s++) {
		if (m[s] > m[best]) {
			best = s;
		}
	}
	return best;
}

// AGPL-derived: M0LTE.Fec TailBitingViterbiDecoder.cs/Decode (here integer metrics and a windowed traceback)
void ofdm_viterbi(ofdm_vit_t *v, const ofdm_code_t *c, uint32_t n, ofdm_llr_fn llr, void *ctx, uint8_t *out)
{
	unsigned k = c->k, states = 1u << (k - 1), half = states >> 1;
	for (unsigned r = 0; r < (2u << (k - 1)); r++) {
		v->out[r] = (uint8_t)((parity(r & c->t1) << 1) | parity(r & c->t2));
	}
	uint32_t w = 6u * k < n ? 6u * k : n, steps = n + 2u * w, done = 0;
	int32_t *cur = v->pm[0], *nxt = v->pm[1];
	memset(cur, 0, states * sizeof(cur[0]));
	for (uint32_t e = 0; e < steps; e++) {
		uint32_t t = e + n - w;
		while (t >= n) {
			t -= n;
		}
		int32_t l1, l2, bm[4];
		llr(ctx, t, &l1, &l2);
		bm[0] = l1 + l2;
		bm[1] = l1 - l2;
		bm[2] = -l1 + l2;
		bm[3] = -l1 - l2;
		// Both generators have their first and last taps, so the two branches into a state pair carry
		// complementary outputs: a butterfly per predecessor pair (j, j + half) -> states (2j, 2j + 1)
		uint32_t *d = v->dec[e % OFDM_VIT_RING], word = 0;
		for (unsigned j = 0; j < half; j++) {
			int32_t b = bm[v->out[2 * j]], p0 = cur[j], p1 = cur[j + half];
			int32_t a0 = p0 + b, a1 = p1 - b, c0 = p0 - b, c1 = p1 + b;
			unsigned sh = (2 * j) & 31u;
			if (a1 > a0) {
				nxt[2 * j] = a1;
				word |= 1u << sh;
			} else {
				nxt[2 * j] = a0;
			}
			if (c1 > c0) {
				nxt[2 * j + 1] = c1;
				word |= 2u << sh;
			} else {
				nxt[2 * j + 1] = c0;
			}
			if (sh == 30u) {
				d[j >> 4] = word;
				word = 0;
			}
		}
		int32_t *sw = cur;
		cur = nxt;
		nxt = sw;
		if ((e & 255u) == 255u) {
			int32_t top = cur[vit_best(cur, states)];
			for (unsigned s = 0; s < states; s++) {
				cur[s] -= top;
			}
		}
		if (e + 1u < steps && e + 1u >= done + VIT_DEPTH + VIT_BLOCK) {
			unsigned st = vit_best(cur, states);
			uint32_t x = e;
			for (; x > e - VIT_DEPTH; x--) {
				st = vit_prev(v, k, x, st);
			}
			for (;; x--) {
				vit_out(k, x, w, n, st, out);
				st = vit_prev(v, k, x, st);
				if (x == done) {
					break;
				}
			}
			done = e - VIT_DEPTH + 1u;
		}
	}
	unsigned st = vit_best(cur, states);
	for (uint32_t x = steps; x-- > done;) {
		vit_out(k, x, w, n, st, out);
		st = vit_prev(v, k, x, st);
	}
}

// --- Channel estimate ---

int32_t ofdm_slope(const ofdm_c32 *h, int n)
{
	int64_t re = 0, im = 0;
	for (int c = 1; c < n; c++) {
		re += (int64_t)h[c].re * h[c - 1].re + (int64_t)h[c].im * h[c - 1].im;
		im += (int64_t)h[c].im * h[c - 1].re - (int64_t)h[c].re * h[c - 1].im;
	}
	return ofdm_atan2(im, re);
}

static void turn_ramp(ofdm_c32 *h, int n, uint32_t step)	// h[c] x e^(j step c)
{
	uint32_t ph = 0;
	for (int c = 0; c < n; c++, ph += step) {
		int32_t co, si;
		ofdm_cossin(ph, &co, &si);
		int32_t re = h[c].re, im = h[c].im;
		h[c].re = ofdm_mulq15(re, co) - ofdm_mulq15(im, si);
		h[c].im = ofdm_mulq15(re, si) + ofdm_mulq15(im, co);
	}
}

// AGPL-derived: pdn-soundmodem OfdmFmBurstCodec.cs/Denoise (here the estimate scaled to 10 bits and the twiddles to
// Q13 so a whole transform sums in 32 bits: n x 2^10 x 2^13 < 2^31; the inverse skips the taps the gain zeroed)
void ofdm_denoise(ofdm_c32 *h, int n, int64_t noise, ofdm_c32 *d)
{
	const int16_t *tc, *ts;
	if (n == 116) {
		tc = ofdm_dn116_cos;
		ts = ofdm_dn116_sin;
	} else if (n == 248) {
		tc = ofdm_dn248_cos;
		ts = ofdm_dn248_sin;
	} else {
		return;
	}
	if (noise <= 0) {
		return;
	}
	uint32_t slope = (uint32_t)ofdm_slope(h, n);
	turn_ramp(h, n, 0u - slope);	// take the delay's ramp off so the response sits at the low taps
	int32_t m = 0;
	for (int c = 0; c < n; c++) {
		int32_t a = h[c].re < 0 ? -h[c].re : h[c].re, b = h[c].im < 0 ? -h[c].im : h[c].im;
		m = a + b > m ? a + b : m;	// bounds |Re(h e^(j t))|
	}
	int sh = ofdm_bits64((uint64_t)m) - 10;
	sh = sh > 0 ? sh : 0;
	for (int c = 0; c < n; c++) {
		h[c].re >>= sh;
		h[c].im >>= sh;
	}
	noise = (noise >> 2 * sh) * 64;	// Q3 squared
	for (int k = 0; k < n; k++) {
		int32_t sr = 0, si = 0;
		int step = 0;
		for (int c = 0; c < n; c++) {
			int32_t co = tc[step] >> 2, sn = ts[step] >> 2;
			sr += h[c].re * co - h[c].im * sn;
			si += h[c].re * sn + h[c].im * co;
			step += k;
			if (step >= n) {
				step -= n;
			}
		}
		d[k].re = (sr / n) >> 10;	// the estimate's units with 3 bits more (Q3)
		d[k].im = (si / n) >> 10;
	}
	int64_t per_tap = noise / n;
	for (int k = 0; k < n; k++) {
		int64_t p = (int64_t)(d[k].re * d[k].re) + d[k].im * d[k].im;
		int64_t sig = p > per_tap ? p - per_tap : 0;
		if (!sig) {
			d[k].re = d[k].im = 0;
			continue;
		}
		int32_t g = (int32_t)((sig << 15) / (sig + per_tap));	// Q15 Wiener gain
		d[k].re = ofdm_mulq15(d[k].re, g);
		d[k].im = ofdm_mulq15(d[k].im, g);
	}
	for (int c = 0; c < n; c++) {
		int32_t sr = 0, si = 0;
		int step = 0;
		for (int k = 0; k < n; k++) {
			if (d[k].re | d[k].im) {
				int32_t co = tc[step] >> 2, sn = -ts[step] >> 2;
				sr += d[k].re * co - d[k].im * sn;
				si += d[k].re * sn + d[k].im * co;
			}
			step += c;
			if (step >= n) {
				step -= n;
			}
		}
		h[c].re = ((sr + 32768) >> 16) * (1 << sh);	// Q3 x Q13
		h[c].im = ((si + 32768) >> 16) * (1 << sh);
	}
	turn_ramp(h, n, slope);
}
