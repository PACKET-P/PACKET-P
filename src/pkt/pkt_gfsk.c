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
// C4FSK 19200: the share of each neighbour symbol in a symbol's sample (Gaussian BT 0.6 at 9600 symbols/s through a
// receive chain flat to about 6 kHz: an alternating preamble arrives at 0.68 of a run of one level, (1 - 2a) / (1 + 2a)),
// taken out by a three-tap equalizer on the symbol samples. In 1/256
#define C4_ISI		24
// C4FSK 9600 (4800 symbols/s) from the 8 kHz copy: BT 0.6 through the copy's ~3.4 kHz
#ifndef C4_4800_LPF
#define C4_4800_LPF	lpf8pw
#endif
#ifndef C4_ISI_4800
#define C4_ISI_4800	0	// the equalizer off: best in the channel model (24 lost 1.5 dB)
#endif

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
	r->isi = C4_ISI;
	load_lpf(r, lpf24pw, 12u);
	pkt_il2p_rx_sync(&r->il2p, PKT_C4FSK_SYNC_WORD, 32u, 0xAAu, 2u);	// 16 symbols: two bits wrong, as the hat
}

void pkt_gfsk_rx_init_c4_4800(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	(void)pkt_gfsk_rx_init_baud(r, PKT_GFSK_BAUD, frame, ctx);
	r->levels = 4u;
	r->isi = C4_ISI_4800;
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

static inline int32_t clamp16(int32_t v)
{
	return v > 16383 ? 16383 : v < -16383 ? -16383 : v;
}

static PKT_HOT void symbol(pkt_gfsk_rx_t *r)
{
	int32_t y = lpf_at(r, r->t);
	int32_t vs = y * 256;	// x 256: room for the slow decay's steps at a weak signal (a few hundred counts)
	// The envelope from the symbol instants: up quickly, down slowly (as the 10-point trackers did over a symbol)
	r->hi += (vs > r->hi) ? toward(vs - r->hi, PKT_GFSK_ENV_ATT) : toward((vs - r->hi) * 5, 11);
	r->lo += (vs < r->lo) ? toward(vs - r->lo, PKT_GFSK_ENV_ATT) : toward((vs - r->lo) * 5, 11);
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
		// Equalize and decide the symbol before this one: its neighbours' shares taken out
		int32_t prev = r->sv[1];
		int32_t eq = prev - (((r->sv[0] + vs - 2 * mid) * r->isi) >> 8);	// under 2^30: 32 bits
		r->sv[0] = prev;
		r->sv[1] = vs;
		if (lv[0] == lv[3]) {
			int32_t o = r->hi / 2 - r->lo / 2;
			lv[0] = mid + o;
			lv[1] = mid + o / 3;
			lv[2] = mid - o / 3;
			lv[3] = mid - o;
		}
		unsigned d = eq > mid ? (eq > lv[0] / 2 + lv[1] / 2 ? 0u : 1u) : (eq > lv[2] / 2 + lv[3] / 2 ? 2u : 3u);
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
		r->ia = (1 << 20) / (a < 32 ? 32 : a > 16383 ? 16383 : a);
	}
	// Gardner, where the symbol moved (the instant half a symbol back sits on the move): positive when the instants
	// are early. Only then is that instant filtered at all; with no move it says nothing
	int32_t dy = (yp - vs) >> 8;
	if (dy > (amp >> 9) || -dy > (amp >> 9)) {
		int32_t ym = lpf_at(r, r->t - r->sps / 2) - (mid >> 8);
		// Both in amplitudes (Q12), their product Q12 of the amplitude squared: 32 bits throughout
		int32_t u = clamp16((clamp16(ym) * r->ia) >> 8), v = clamp16((clamp16(dy) * r->ia) >> 8);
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
