// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// IL2P with the NinoTNC CRC trailer (il2p.h). The header field layout and the type 1 rules follow the IL2P draft
// as Dire Wolf implements it (il2p_header.c), so frames it encodes are read by Dire Wolf, QtSoundModem and NinoTNC.
#include "il2p.h"

#include <string.h>

// --- GF(256), poly 0x11D ---

static const uint8_t gf_exp[255] = {
	0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1D, 0x3A, 0x74, 0xE8, 0xCD, 0x87, 0x13, 0x26,
	0x4C, 0x98, 0x2D, 0x5A, 0xB4, 0x75, 0xEA, 0xC9, 0x8F, 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0,
	0x9D, 0x27, 0x4E, 0x9C, 0x25, 0x4A, 0x94, 0x35, 0x6A, 0xD4, 0xB5, 0x77, 0xEE, 0xC1, 0x9F, 0x23,
	0x46, 0x8C, 0x05, 0x0A, 0x14, 0x28, 0x50, 0xA0, 0x5D, 0xBA, 0x69, 0xD2, 0xB9, 0x6F, 0xDE, 0xA1,
	0x5F, 0xBE, 0x61, 0xC2, 0x99, 0x2F, 0x5E, 0xBC, 0x65, 0xCA, 0x89, 0x0F, 0x1E, 0x3C, 0x78, 0xF0,
	0xFD, 0xE7, 0xD3, 0xBB, 0x6B, 0xD6, 0xB1, 0x7F, 0xFE, 0xE1, 0xDF, 0xA3, 0x5B, 0xB6, 0x71, 0xE2,
	0xD9, 0xAF, 0x43, 0x86, 0x11, 0x22, 0x44, 0x88, 0x0D, 0x1A, 0x34, 0x68, 0xD0, 0xBD, 0x67, 0xCE,
	0x81, 0x1F, 0x3E, 0x7C, 0xF8, 0xED, 0xC7, 0x93, 0x3B, 0x76, 0xEC, 0xC5, 0x97, 0x33, 0x66, 0xCC,
	0x85, 0x17, 0x2E, 0x5C, 0xB8, 0x6D, 0xDA, 0xA9, 0x4F, 0x9E, 0x21, 0x42, 0x84, 0x15, 0x2A, 0x54,
	0xA8, 0x4D, 0x9A, 0x29, 0x52, 0xA4, 0x55, 0xAA, 0x49, 0x92, 0x39, 0x72, 0xE4, 0xD5, 0xB7, 0x73,
	0xE6, 0xD1, 0xBF, 0x63, 0xC6, 0x91, 0x3F, 0x7E, 0xFC, 0xE5, 0xD7, 0xB3, 0x7B, 0xF6, 0xF1, 0xFF,
	0xE3, 0xDB, 0xAB, 0x4B, 0x96, 0x31, 0x62, 0xC4, 0x95, 0x37, 0x6E, 0xDC, 0xA5, 0x57, 0xAE, 0x41,
	0x82, 0x19, 0x32, 0x64, 0xC8, 0x8D, 0x07, 0x0E, 0x1C, 0x38, 0x70, 0xE0, 0xDD, 0xA7, 0x53, 0xA6,
	0x51, 0xA2, 0x59, 0xB2, 0x79, 0xF2, 0xF9, 0xEF, 0xC3, 0x9B, 0x2B, 0x56, 0xAC, 0x45, 0x8A, 0x09,
	0x12, 0x24, 0x48, 0x90, 0x3D, 0x7A, 0xF4, 0xF5, 0xF7, 0xF3, 0xFB, 0xEB, 0xCB, 0x8B, 0x0B, 0x16,
	0x2C, 0x58, 0xB0, 0x7D, 0xFA, 0xE9, 0xCF, 0x83, 0x1B, 0x36, 0x6C, 0xD8, 0xAD, 0x47, 0x8E,
};

static const uint8_t gf_log[256] = {
	0xFF, 0x00, 0x01, 0x19, 0x02, 0x32, 0x1A, 0xC6, 0x03, 0xDF, 0x33, 0xEE, 0x1B, 0x68, 0xC7, 0x4B,
	0x04, 0x64, 0xE0, 0x0E, 0x34, 0x8D, 0xEF, 0x81, 0x1C, 0xC1, 0x69, 0xF8, 0xC8, 0x08, 0x4C, 0x71,
	0x05, 0x8A, 0x65, 0x2F, 0xE1, 0x24, 0x0F, 0x21, 0x35, 0x93, 0x8E, 0xDA, 0xF0, 0x12, 0x82, 0x45,
	0x1D, 0xB5, 0xC2, 0x7D, 0x6A, 0x27, 0xF9, 0xB9, 0xC9, 0x9A, 0x09, 0x78, 0x4D, 0xE4, 0x72, 0xA6,
	0x06, 0xBF, 0x8B, 0x62, 0x66, 0xDD, 0x30, 0xFD, 0xE2, 0x98, 0x25, 0xB3, 0x10, 0x91, 0x22, 0x88,
	0x36, 0xD0, 0x94, 0xCE, 0x8F, 0x96, 0xDB, 0xBD, 0xF1, 0xD2, 0x13, 0x5C, 0x83, 0x38, 0x46, 0x40,
	0x1E, 0x42, 0xB6, 0xA3, 0xC3, 0x48, 0x7E, 0x6E, 0x6B, 0x3A, 0x28, 0x54, 0xFA, 0x85, 0xBA, 0x3D,
	0xCA, 0x5E, 0x9B, 0x9F, 0x0A, 0x15, 0x79, 0x2B, 0x4E, 0xD4, 0xE5, 0xAC, 0x73, 0xF3, 0xA7, 0x57,
	0x07, 0x70, 0xC0, 0xF7, 0x8C, 0x80, 0x63, 0x0D, 0x67, 0x4A, 0xDE, 0xED, 0x31, 0xC5, 0xFE, 0x18,
	0xE3, 0xA5, 0x99, 0x77, 0x26, 0xB8, 0xB4, 0x7C, 0x11, 0x44, 0x92, 0xD9, 0x23, 0x20, 0x89, 0x2E,
	0x37, 0x3F, 0xD1, 0x5B, 0x95, 0xBC, 0xCF, 0xCD, 0x90, 0x87, 0x97, 0xB2, 0xDC, 0xFC, 0xBE, 0x61,
	0xF2, 0x56, 0xD3, 0xAB, 0x14, 0x2A, 0x5D, 0x9E, 0x84, 0x3C, 0x39, 0x53, 0x47, 0x6D, 0x41, 0xA2,
	0x1F, 0x2D, 0x43, 0xD8, 0xB7, 0x7B, 0xA4, 0x76, 0xC4, 0x17, 0x49, 0xEC, 0x7F, 0x0C, 0x6F, 0xF6,
	0x6C, 0xA1, 0x3B, 0x52, 0x29, 0x9D, 0x55, 0xAA, 0xFB, 0x60, 0x86, 0xB1, 0xBB, 0xCC, 0x3E, 0x5A,
	0xCB, 0x59, 0x5F, 0xB0, 0x9C, 0xA9, 0xA0, 0x51, 0x0B, 0xF5, 0x16, 0xEB, 0x7A, 0x75, 0x2C, 0xD7,
	0x4F, 0xAE, 0xD5, 0xE9, 0xE6, 0xE7, 0xAD, 0xE8, 0x74, 0xD6, 0xF4, 0xEA, 0xA8, 0x50, 0x58, 0xAF,
};

static inline uint8_t gf_mul(uint8_t a, uint8_t b)
{
	if (a == 0 || b == 0) {
		return 0;
	}
	unsigned s = (unsigned)gf_log[a] + gf_log[b];
	return gf_exp[s >= 255u ? s - 255u : s];
}

static inline uint8_t gf_div(uint8_t a, uint8_t b)	// b != 0
{
	if (a == 0) {
		return 0;
	}
	int s = (int)gf_log[a] - (int)gf_log[b];
	return gf_exp[s < 0 ? s + 255 : s];
}

static inline uint8_t gf_pow_a(int e)	// alpha^e, any e
{
	e %= 255;
	return gf_exp[e < 0 ? e + 255 : e];
}

#define RS_MAX_ROOTS	16u

// g(x) = prod (x - alpha^i), i = 0..nroots-1 (first consecutive root 1); g[i] is the x^i coefficient, g[nroots] = 1
static void rs_genpoly(uint8_t *g, unsigned nroots)
{
	memset(g, 0, RS_MAX_ROOTS + 1u);
	g[0] = 1;
	for (unsigned i = 0; i < nroots; i++) {
		uint8_t r = gf_exp[i];
		for (unsigned j = i + 1u; j > 0; j--) {
			g[j] = (uint8_t)(g[j - 1u] ^ gf_mul(g[j], r));
		}
		g[0] = gf_mul(g[0], r);
	}
}

void il2p_rs_encode(uint8_t *block, size_t n, unsigned nroots)
{
	uint8_t g[RS_MAX_ROOTS + 1u];
	uint8_t r[RS_MAX_ROOTS];	// remainder, r[i] the x^i coefficient
	rs_genpoly(g, nroots);
	memset(r, 0, sizeof(r));
	size_t k = n - nroots;
	for (size_t i = 0; i < k; i++) {
		uint8_t fb = (uint8_t)(block[i] ^ r[nroots - 1u]);
		for (unsigned j = nroots - 1u; j > 0; j--) {
			r[j] = (uint8_t)(r[j - 1u] ^ gf_mul(fb, g[j]));
		}
		r[0] = gf_mul(fb, g[0]);
	}
	for (unsigned j = 0; j < nroots; j++) {
		block[k + j] = r[nroots - 1u - j];	// highest degree first
	}
}

// block[0] is the coefficient of x^(n-1)
int il2p_rs_decode(uint8_t *block, size_t n, unsigned nroots)
{
	uint8_t s[RS_MAX_ROOTS];
	bool any = false;
	for (unsigned i = 0; i < nroots; i++) {
		uint8_t a = gf_exp[i], v = 0;
		for (size_t j = 0; j < n; j++) {
			v = (uint8_t)(gf_mul(v, a) ^ block[j]);
		}
		s[i] = v;
		any |= v != 0;
	}
	if (!any) {
		return 0;
	}
	// Berlekamp-Massey: lambda(x), lambda[0] = 1
	uint8_t lam[RS_MAX_ROOTS + 1u] = {1}, b[RS_MAX_ROOTS + 1u] = {1}, t[RS_MAX_ROOTS + 1u];
	unsigned L = 0, m = 1;
	uint8_t bd = 1;
	for (unsigned r = 0; r < nroots; r++) {
		uint8_t d = s[r];
		for (unsigned i = 1; i <= L; i++) {
			d ^= gf_mul(lam[i], s[r - i]);
		}
		if (d == 0) {
			m++;
			continue;
		}
		uint8_t coef = gf_div(d, bd);
		memcpy(t, lam, sizeof(t));
		for (unsigned i = 0; i + m <= nroots; i++) {
			lam[i + m] ^= gf_mul(coef, b[i]);
		}
		if (2u * L <= r) {
			L = r + 1u - L;
			memcpy(b, t, sizeof(b));
			bd = d;
			m = 1;
		} else {
			m++;
		}
	}
	if (L == 0 || 2u * L > nroots) {
		return -1;
	}
	// omega(x) = s(x) lambda(x) mod x^nroots
	uint8_t om[RS_MAX_ROOTS];
	for (unsigned i = 0; i < nroots; i++) {
		uint8_t v = 0;
		for (unsigned j = 0; j <= i && j <= L; j++) {
			v ^= gf_mul(lam[j], s[i - j]);
		}
		om[i] = v;
	}
	// Chien search over the positions the shortened block has, Forney for each root
	unsigned found = 0;
	uint8_t pos[RS_MAX_ROOTS], val[RS_MAX_ROOTS];
	for (size_t j = 0; j < n && found < L; j++) {
		int deg = (int)(n - 1u - j);
		uint8_t xinv = gf_pow_a(-deg);	// X^-1, X = alpha^deg
		uint8_t v = 0, xp = 1;
		for (unsigned i = 0; i <= L; i++) {
			v ^= gf_mul(lam[i], xp);
			xp = gf_mul(xp, xinv);
		}
		if (v != 0) {
			continue;
		}
		uint8_t num = 0, den = 0;
		xp = 1;
		for (unsigned i = 0; i < nroots; i++) {
			num ^= gf_mul(om[i], xp);
			xp = gf_mul(xp, xinv);
		}
		xp = 1;	// lambda'(x): the odd terms, x^(i-1)
		for (unsigned i = 1; i <= L; i += 2) {
			den ^= gf_mul(lam[i], xp);
			xp = gf_mul(xp, gf_mul(xinv, xinv));
		}
		if (den == 0) {
			return -1;
		}
		pos[found] = (uint8_t)j;
		val[found] = gf_mul(gf_pow_a(deg), gf_div(num, den));	// X^(1 - first root), first root 0
		found++;
	}
	if (found != L) {
		return -1;	// roots outside the block (the shortened code's zeros) or not enough of them
	}
	for (unsigned i = 0; i < found; i++) {
		block[pos[i]] ^= val[i];
	}
	return (int)found;
}

// --- Scrambler (x^9 + x^4 + 1, as Dire Wolf's il2p_scramble.c) ---

static inline int scramble_bit(int in, int *state)
{
	int out = ((*state >> 4) ^ *state) & 1;
	*state = ((((in ^ *state) & 1) << 9) | (*state ^ ((*state & 1) << 4))) >> 1;
	return out;
}

static inline int descramble_bit(int in, int *state)
{
	int out = (in ^ *state) & 1;
	*state = ((*state >> 1) | ((in & 1) << 8)) ^ ((in & 1) << 3);
	return out;
}

void il2p_scramble(const uint8_t *in, uint8_t *out, size_t n)
{
	int st = 0x00F;
	size_t ob = 0;
	uint8_t om = 0x80;
	bool skipping = true;	// the first five bits out are the register's fill
	memset(out, 0, n);
	for (size_t ib = 0; ib < n; ib++) {
		for (unsigned im = 0x80; im != 0; im >>= 1) {
			int s = scramble_bit((in[ib] & im) != 0, &st);
			if (ib == 0 && im == 0x04) {
				skipping = false;
			}
			if (!skipping) {
				if (s) {
					out[ob] |= om;
				}
				om >>= 1;
				if (om == 0) {
					om = 0x80;
					ob++;
				}
			}
		}
	}
	for (int k = 0; k < 5; k++) {	// flush
		if (scramble_bit(0, &st)) {
			out[ob] |= om;
		}
		om >>= 1;
		if (om == 0) {
			om = 0x80;
			ob++;
		}
	}
}

void il2p_descramble(const uint8_t *in, uint8_t *out, size_t n)
{
	int st = 0x1F0;
	for (size_t i = 0; i < n; i++) {
		uint8_t o = 0;
		for (unsigned m = 0x80; m != 0; m >>= 1) {
			if (descramble_bit((in[i] & m) != 0, &st)) {
				o |= (uint8_t)m;
			}
		}
		out[i] = o;
	}
}

// --- CRC trailer ---

uint16_t il2p_fcs(const uint8_t *p, size_t n)
{
	uint16_t c = 0xFFFF;
	while (n-- > 0) {
		c ^= *p++;
		for (int i = 0; i < 8; i++) {
			c = (c & 1u) ? (uint16_t)((c >> 1) ^ 0x8408u) : (uint16_t)(c >> 1);
		}
	}
	return (uint16_t)~c;
}

static const uint8_t hamming_enc[16] = {
	0x00, 0x71, 0x62, 0x13, 0x54, 0x25, 0x36, 0x47, 0x38, 0x49, 0x5A, 0x2B, 0x6C, 0x1D, 0x0E, 0x7F,
};

uint8_t il2p_hamming_enc(uint8_t nibble)
{
	return hamming_enc[nibble & 0x0Fu];
}

uint8_t il2p_hamming_dec(uint8_t code)	// nearest codeword: unique, the code is perfect
{
	unsigned best = 0, bestd = 8;
	for (unsigned i = 0; i < 16u; i++) {
		unsigned d = (unsigned)__builtin_popcount((code ^ hamming_enc[i]) & 0x7Fu);
		if (d < bestd) {
			bestd = d;
			best = i;
		}
	}
	return (uint8_t)best;
}

// --- Header fields: a field's bits sit in one bit position of consecutive header bytes, MSB first ---

static void set_field(uint8_t *hdr, unsigned bit, unsigned lsb_index, unsigned width, unsigned value)
{
	while (width > 0 && value != 0) {
		if (value & 1u) {
			hdr[lsb_index] |= (uint8_t)(1u << bit);
		}
		value >>= 1;
		lsb_index--;
		width--;
	}
}

static unsigned get_field(const uint8_t *hdr, unsigned bit, unsigned lsb_index, unsigned width)
{
	unsigned r = 0;
	for (unsigned i = lsb_index + 1u - width; i <= lsb_index; i++) {
		r = (r << 1) | ((hdr[i] >> bit) & 1u);
	}
	return r;
}

#define F_UI(h, v)	set_field(h, 6, 0, 1, v)
#define F_PID(h, v)	set_field(h, 6, 4, 4, v)
#define F_CTRL(h, v)	set_field(h, 6, 11, 7, v)
#define F_FEC(h, v)	set_field(h, 7, 0, 1, v)
#define F_TYPE(h, v)	set_field(h, 7, 1, 1, v)
#define F_COUNT(h, v)	set_field(h, 7, 11, 10, v)
#define G_UI(h)		get_field(h, 6, 0, 1)
#define G_PID(h)	get_field(h, 6, 4, 4)
#define G_CTRL(h)	get_field(h, 6, 11, 7)
#define G_FEC(h)	get_field(h, 7, 0, 1)
#define G_TYPE(h)	get_field(h, 7, 1, 1)
#define G_COUNT(h)	get_field(h, 7, 11, 10)

static int encode_pid(uint8_t pid)
{
	if ((pid & 0x30u) == 0x20u || (pid & 0x30u) == 0x10u) {
		return 0x2;	// AX.25 layer 3
	}
	switch (pid) {
	case 0x01: return 0x3;
	case 0x06: return 0x4;
	case 0x07: return 0x5;
	case 0x08: return 0x6;
	case 0xCC: return 0xB;
	case 0xCD: return 0xC;
	case 0xCE: return 0xD;
	case 0xCF: return 0xE;
	case 0xF0: return 0xF;
	default: return -1;
	}
}

static const uint8_t decode_pid[16] = {
	0xF0, 0xF0, 0x20, 0x01, 0x06, 0x07, 0x08, 0xF0, 0xF0, 0xF0, 0xF0, 0xCC, 0xCD, 0xCE, 0xCF, 0xF0,
};

// U frame opcodes (P/F bit clear), by the IL2P control field's bits 5-3
static const uint8_t u_opcode[8] = {0x2F, 0x43, 0x0F, 0x63, 0x87, 0x03, 0xAF, 0xE3};

// A two-address frame with sixbit callsigns and a translatable control/PID: the type 1 header. Returns the offset of
// the info field in the frame (15 or 16; the payload is what follows), or -1 for type 0
static int type1_header(const uint8_t *f, size_t n, uint8_t *hdr)
{
	memset(hdr, 0, IL2P_HDR_BYTES);
	if (n < 15u || (f[13] & 0x01u) == 0 || (f[6] & 0x01u) != 0) {
		return -1;	// not exactly two addresses
	}
	if ((f[6] & 0x80u) == (f[13] & 0x80u)) {
		return -1;	// AX.25 v1 C bits: no command/response to carry
	}
	for (unsigned i = 0; i < 6u; i++) {
		uint8_t d = f[i] >> 1, s = f[7u + i] >> 1;
		if (d < 0x20u || d > 0x5Fu || s < 0x20u || s > 0x5Fu || (f[i] & 1u) || (f[7u + i] & 1u)) {
			return -1;
		}
		hdr[i] = (uint8_t)(d - 0x20u);
		hdr[6u + i] = (uint8_t)(s - 0x20u);
	}
	hdr[12] = (uint8_t)((((f[6] >> 1) & 0x0Fu) << 4) | ((f[13] >> 1) & 0x0Fu));
	bool cmd = (f[6] & 0x80u) != 0;
	uint8_t c = f[14];
	unsigned pf = (c >> 4) & 1u;
	int off;
	if ((c & 0x01u) == 0) {		// I
		if (n < 16u) {
			return -1;
		}
		int pid = encode_pid(f[15]);
		if (pid < 0) {
			return -1;
		}
		F_PID(hdr, (unsigned)pid);
		F_CTRL(hdr, (pf << 6) | (((c >> 5) & 7u) << 3) | ((c >> 1) & 7u));
		off = 16;
	} else if ((c & 0x03u) == 0x01u) {	// S
		F_CTRL(hdr, (pf << 6) | (((c >> 5) & 7u) << 3) | ((unsigned)cmd << 2) | ((c >> 2) & 3u));
		off = 15;
	} else {			// U
		uint8_t op = (uint8_t)(c & ~0x10u);
		unsigned k = 8;
		for (unsigned i = 0; i < 8u; i++) {
			if (u_opcode[i] == op) {
				k = i;
			}
		}
		if (k == 8u) {
			return -1;	// SABME and the rest
		}
		if (op == 0x03u) {	// UI
			if (n < 16u) {
				return -1;
			}
			int pid = encode_pid(f[15]);
			if (pid < 0) {
				return -1;
			}
			F_UI(hdr, 1);
			F_PID(hdr, (unsigned)pid);
			off = 16;
		} else {
			F_PID(hdr, 1);
			off = 15;
		}
		F_CTRL(hdr, (pf << 6) | (k << 3) | ((unsigned)cmd << 2));
	}
	return off;
}

static void blocks_for(uint16_t len, bool max_fec, uint8_t *count, uint8_t *small, uint8_t *nlarge,
		       uint8_t *parity)
{
	if (len == 0) {
		*count = *small = *nlarge = *parity = 0;
		return;
	}
	unsigned per = max_fec ? 239u : 247u;
	unsigned c = (len + per - 1u) / per;
	unsigned s = len / c;
	*count = (uint8_t)c;
	*small = (uint8_t)s;
	*nlarge = (uint8_t)(len - c * s);
	if (max_fec) {
		*parity = 16;
	} else {
		*parity = s <= 61u ? 2 : s <= 123u ? 4 : s <= 185u ? 6 : 8;
	}
}

size_t il2p_encode(const uint8_t *ax25, size_t n, bool max_fec, bool crc, uint8_t *out, size_t max)
{
	uint8_t hdr[IL2P_HDR_BYTES];
	if (n < 15u) {
		return 0;
	}
	int off = type1_header(ax25, n, hdr);
	const uint8_t *pl;
	size_t plen;
	if (off >= 0 && n - (size_t)off <= IL2P_PAYLOAD_MAX) {
		pl = ax25 + off;
		plen = n - (size_t)off;
		F_TYPE(hdr, 1);
	} else {
		if (n > IL2P_PAYLOAD_MAX) {
			return 0;
		}
		memset(hdr, 0, sizeof(hdr));
		pl = ax25;
		plen = n;
	}
	F_FEC(hdr, max_fec ? 1u : 0u);
	F_COUNT(hdr, (unsigned)plen);

	uint8_t count, small, nlarge, parity;
	blocks_for((uint16_t)plen, max_fec, &count, &small, &nlarge, &parity);
	size_t total = IL2P_HDR_ENC + plen + (size_t)count * parity + (crc ? IL2P_CRC_BYTES : 0u);
	if (total > max) {
		return 0;
	}
	il2p_scramble(hdr, out, IL2P_HDR_BYTES);
	il2p_rs_encode(out, IL2P_HDR_ENC, 2);
	size_t at = IL2P_HDR_ENC;
	for (unsigned b = 0; b < count; b++) {
		size_t sz = small + (b < nlarge ? 1u : 0u);	// the large blocks first
		il2p_scramble(pl, out + at, sz);
		il2p_rs_encode(out + at, sz + parity, parity);
		pl += sz;
		at += sz + parity;
	}
	if (crc) {
		uint16_t c = il2p_fcs(ax25, n);
		out[at++] = il2p_hamming_enc((uint8_t)(c >> 12));
		out[at++] = il2p_hamming_enc((uint8_t)(c >> 8));
		out[at++] = il2p_hamming_enc((uint8_t)(c >> 4));
		out[at++] = il2p_hamming_enc((uint8_t)c);
	}
	return at;
}

int il2p_header(const uint8_t enc[IL2P_HDR_ENC], bool crc, il2p_hdr_t *h)
{
	uint8_t b[IL2P_HDR_ENC];
	memcpy(b, enc, sizeof(b));
	int fixed = il2p_rs_decode(b, IL2P_HDR_ENC, 2);
	if (fixed < 0) {
		return -1;
	}
	il2p_descramble(b, h->hdr, IL2P_HDR_BYTES);
	h->fixed = (uint8_t)fixed;
	h->type1 = G_TYPE(h->hdr) != 0;
	// Byte 0 bit 7 is reserved in the specification (draft v0.6): its examples, NinoTNC and pdn-soundmodem leave it
	// clear and always send maximum FEC (16 parity symbols a block), while Dire Wolf and earlier drafts set it. Every
	// sender uses maximum FEC now, so the bit is ignored on receive, as pdn-soundmodem does
	h->max_fec = true;
	h->payload = (uint16_t)G_COUNT(h->hdr);
	if (!h->type1 && h->payload < 15u) {
		return -1;	// a type 0 payload is a whole AX.25 frame
	}
	if (h->type1) {
		for (unsigned i = 0; i < 12u; i++) {	// callsigns: upper case letters, digits, trailing spaces
			uint8_t ch = (uint8_t)((h->hdr[i] & 0x3Fu) + 0x20u);
			bool tail = true;
			for (unsigned k = i; k < (i < 6u ? 6u : 12u); k++) {
				tail &= (h->hdr[k] & 0x3Fu) == 0;
			}
			if (!tail && !((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))) {
				return -1;
			}
		}
	}
	uint8_t count, small, nlarge, parity;
	blocks_for(h->payload, h->max_fec, &count, &small, &nlarge, &parity);
	h->blocks = count;
	h->enc_payload = (uint16_t)(h->payload + count * parity);
	return (int)h->enc_payload + (crc ? (int)IL2P_CRC_BYTES : 0);
}

int il2p_frame(const il2p_hdr_t *h, const uint8_t *enc, bool crc, uint8_t *ax25, size_t max, int *fixed)
{
	size_t at = 0;
	const uint8_t *hd = h->hdr;
	if (h->type1) {
		if (max < 16u) {
			return -1;
		}
		bool cmd = (G_CTRL(hd) & 0x04u) != 0;
		unsigned pid = G_PID(hd), ctrl = G_CTRL(hd), pf = (ctrl >> 6) & 1u;
		for (unsigned i = 0; i < 6u; i++) {
			ax25[i] = (uint8_t)(((hd[i] & 0x3Fu) + 0x20u) << 1);
			ax25[7u + i] = (uint8_t)(((hd[6u + i] & 0x3Fu) + 0x20u) << 1);
		}
		ax25[6] = (uint8_t)(0x60u | ((hd[12] >> 4) << 1));
		ax25[13] = (uint8_t)(0x61u | ((hd[12] & 0x0Fu) << 1));
		bool has_pid = false;
		if (pid == 0) {			// S
			ax25[14] = (uint8_t)((((ctrl >> 3) & 7u) << 5) | (pf << 4) | ((ctrl & 3u) << 2) | 0x01u);
		} else if (pid == 1) {		// U, not UI
			ax25[14] = (uint8_t)(u_opcode[(ctrl >> 3) & 7u] | (pf << 4));
		} else if (G_UI(hd)) {		// UI
			ax25[14] = (uint8_t)(0x03u | (pf << 4));
			has_pid = true;
		} else {			// I: always a command
			cmd = true;
			ax25[14] = (uint8_t)((((ctrl >> 3) & 7u) << 5) | (pf << 4) | ((ctrl & 7u) << 1));
			has_pid = true;
		}
		if (cmd) {
			ax25[6] |= 0x80u;
		} else {
			ax25[13] |= 0x80u;
		}
		at = 15;
		if (has_pid) {
			ax25[15] = decode_pid[pid];
			at = 16;
		}
	}
	if (at + h->payload > max) {
		return -1;
	}
	uint8_t count, small, nlarge, parity;
	blocks_for(h->payload, h->max_fec, &count, &small, &nlarge, &parity);
	int fx = 0;
	for (unsigned b = 0; b < count; b++) {
		size_t sz = small + (b < nlarge ? 1u : 0u);
		uint8_t blk[255];
		memcpy(blk, enc, sz + parity);
		int r = il2p_rs_decode(blk, sz + parity, parity);
		if (r < 0) {
			return -1;
		}
		fx += r;
		il2p_descramble(blk, ax25 + at, sz);
		enc += sz + parity;
		at += sz;
	}
	if (fixed != NULL) {
		*fixed = fx;
	}
	if (crc) {
		uint16_t c = (uint16_t)((il2p_hamming_dec(enc[0]) << 12) | (il2p_hamming_dec(enc[1]) << 8) |
					(il2p_hamming_dec(enc[2]) << 4) | il2p_hamming_dec(enc[3]));
		if (c != il2p_fcs(ax25, at)) {
			return -1;
		}
	}
	return (int)at;
}
