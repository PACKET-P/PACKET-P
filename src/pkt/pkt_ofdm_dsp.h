// OFDM-FM building blocks (internal to pkt_ofdm.c): the 1024-point real FFT, fixed-point trigonometry, the
// burst's framing (CRC, scrambler, pad bits), the convolutional code (tail-biting, punctured, golden-prime
// interleaved) and its Viterbi decoder, and the channel estimate's delay-domain denoiser. No float: phases are
// uint32 turns (2^32 = one cycle), constellation points Q12 (1.0 = 4096), twiddles Q15.
#ifndef PKT_OFDM_DSP_H
#define PKT_OFDM_DSP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OFDM_N		1024
#define OFDM_HALF	512

typedef struct {
	int32_t re, im;
} ofdm_c32;

// --- Arithmetic ---
static inline int32_t ofdm_sat16(int32_t v)
{
	return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}
// a x b / 2^15 (b a Q15 twiddle, |a| < 2^30) in 32-bit multiplies: the CK803S has no 32x32->64 multiply, and
// GCC's __muldi3 for one costs ~25 instructions
static inline __attribute__((always_inline)) int32_t ofdm_mulq15(int32_t a, int32_t b)	// a the data, b the Q15 factor
{
	return (a >> 15) * b + (((a & 0x7FFF) * b + 16384) >> 15);
}
int ofdm_bits64(uint64_t v);			// bit length (0 for 0)
uint32_t ofdm_isqrt64(uint64_t v);		// floor(sqrt(v))

// --- Trigonometry on uint32 turns ---
void ofdm_cossin(uint32_t ph, int32_t *c, int32_t *s);	// Q15, interpolated in the 1024-point table
int32_t ofdm_atan2(int64_t y, int64_t x);		// turns as int32 (+-2^31 = +-pi)

// --- FFT ---
// Real forward transform in place: x[0..1023] in, bins k = 0..511 out as x[2k] (re), x[2k + 1] (im), unscaled
// (X[k] = sum x[n] e^(-j 2 pi k n / 1024)); the Nyquist bin is dropped
void ofdm_rfft(int32_t *x);
// Its inverse, unscaled: bins 0..511 in (the same layout, DC and Nyquist taken as 0), x[n] = sum over all 1024
// hermitian bins of X[k] e^(+j 2 pi k n / 1024) out
void ofdm_irfft(int32_t *x);

// --- Framing ---
uint16_t ofdm_crc16_x25(const uint8_t *p, size_t n);
void ofdm_scramble(uint8_t *p, size_t n);	// its own inverse
int ofdm_pad_bit(uint32_t position);

// --- Coding ---
typedef struct {
	uint8_t k;		// constraint length 7 or 9, 0 for uncoded
	uint8_t period;		// puncture period in info bits
	uint8_t kept;		// coded bits a period
	uint8_t step[8], ab[8];	// coded bit j of a period: info bit step[j] of the period, output ab[j] (0 = T1, 1 = T2)
	uint16_t t1, t2;	// generator polynomials
} ofdm_code_t;

// A header's coding id (pdn's table: 0 none, 1-3 K=7 1/2 2/3 3/4, 4-6 K=9, 7 LDPC, 8-9 K=7 5/6 7/8): false for
// LDPC or an unknown id
bool ofdm_code_init(ofdm_code_t *c, unsigned id);
uint32_t ofdm_coded_bits(const ofdm_code_t *c, uint32_t nbits);
// Coded bit i (before interleaving) of the info bits in `bits` (MSB first, nbits of them)
int ofdm_coded_bit(const ofdm_code_t *c, const uint8_t *bits, uint32_t nbits, uint32_t i);
uint32_t ofdm_gp_b(uint32_t n);			// the interleaver's stride: interleaved[(b i) % n] = coded[i]
uint32_t ofdm_inv_mod(uint32_t a, uint32_t n);	// a^-1 mod n (a, n coprime)

// --- Viterbi (tail-biting, windowed traceback) ---
#define OFDM_VIT_RING	160	// decision ring, steps: traceback depth 96 + output block 64
typedef struct {
	int32_t pm[2][256];
	uint32_t dec[OFDM_VIT_RING][8];
	uint8_t out[512];	// per K-bit register value: (T1 output << 1) | T2 output
} ofdm_vit_t;

// Mother-code LLR pair for info step t (positive means 0; 0 for punctured): the caller's deinterleaving
typedef void (*ofdm_llr_fn)(void *ctx, uint32_t t, int32_t *l1, int32_t *l2);
// Decodes n info bits into out (MSB first, bits set or cleared; out holds (n + 7) / 8 bytes)
void ofdm_viterbi(ofdm_vit_t *v, const ofdm_code_t *c, uint32_t n, ofdm_llr_fn llr, void *ctx, uint8_t *out);

// --- Channel estimate ---
// pdn's delay-domain Wiener denoiser on n carriers (116 or 248), noise = per-bin noise power in |h|^2 units;
// scratch: 2 n int32 pairs
void ofdm_denoise(ofdm_c32 *h, int n, int64_t noise, ofdm_c32 *scratch);
// The mean phase step between neighbouring carriers (turns), i.e. the estimate's delay: -step x 1024 samples
int32_t ofdm_slope(const ofdm_c32 *h, int n);

// --- Constellations (rectangular Gray QAM, bits 1, 2, 4..8) ---
static inline int32_t ofdm_level(unsigned idx, unsigned levels, int32_t a)	// Gray index -> position, Q12
{
	unsigned b = idx;
	for (unsigned s = 1; s < levels; s <<= 1) {
		b ^= b >> s;
	}
	return (int32_t)(2 * (int)b - (int)(levels - 1)) * a;
}

#endif
