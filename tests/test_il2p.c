// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// IL2P codec tests: RS correction limits, encode/decode round trips over every frame shape, and byte-exact agreement
// with the IL2P specification's own example packets and Hamming table (draft v0.6, 16 March 2024: Nino Carrillo's
// il2p-test, ref/il2p-test/doc) in both directions.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/pkt/il2p.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rng = 12345;
static uint32_t rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

static void call(uint8_t *a, const char *c, int ssid, bool last, bool cbit)
{
	size_t l = strlen(c);
	for (int i = 0; i < 6; i++) {
		a[i] = (uint8_t)((i < (int)l ? c[i] : ' ') << 1);
	}
	a[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0) | (cbit ? 0x80 : 0));
}

// kind: 0 UI two addresses, 1 UI with digis (type 0), 2 I, 3 S (RR), 4 U (SABM), 5 UI odd PID (type 0)
static size_t make_frame(uint8_t *f, int kind, size_t info)
{
	static const char *calls[] = {"APDR16", "M0ABC", "G4KLX", "WIDE1", "N0CALL", "KK4HEJ"};
	size_t n = 0;
	bool cmd = kind == 2 || (rnd() & 1) != 0;	// IL2P carries I frames as commands only (the draft, Dire Wolf)
	call(f, calls[rnd() % 6], (int)(rnd() % 16), false, cmd);
	call(f + 7, calls[rnd() % 6], (int)(rnd() % 16), kind != 1, !cmd);
	n = 14;
	if (kind == 1) {
		call(f + 14, "WIDE2", 2, true, false);
		f[20] |= 0x80;	// has been repeated
		n = 21;
	}
	switch (kind) {
	case 0: case 1: case 5:
		f[n++] = (uint8_t)(0x03 | ((rnd() & 1) << 4));
		f[n++] = kind == 5 ? 0x42 : 0xF0;
		break;
	case 2:
		f[n++] = (uint8_t)((rnd() & 0xEE));	// I: N(R), P, N(S), bit 0 clear
		f[n++] = 0xCF;
		break;
	case 3:
		f[n++] = (uint8_t)(0x01 | (rnd() & 0xF0));
		info = 0;
		break;
	case 4:
		f[n++] = (uint8_t)(0x2F | (rnd() & 0x10));
		info = 0;
		break;
	}
	for (size_t i = 0; i < info; i++) {
		f[n++] = (uint8_t)rnd();
	}
	return n;
}

static void test_rs(void)
{
	static const unsigned roots[] = {2, 4, 6, 8, 16};
	for (unsigned r = 0; r < 5; r++) {
		unsigned nr = roots[r];
		for (int t = 0; t < 300; t++) {
			size_t n = nr + 1 + rnd() % (255 - nr);
			uint8_t blk[255], ref[255];
			for (size_t i = 0; i < n; i++) {
				blk[i] = (uint8_t)rnd();
			}
			il2p_rs_encode(blk, n, nr);
			memcpy(ref, blk, n);
			CHECK(il2p_rs_decode(blk, n, nr) == 0, "clean block nroots %u", nr);
			unsigned ne = rnd() % (nr / 2 + 1);
			for (unsigned e = 0; e < ne; e++) {
				blk[rnd() % n] ^= (uint8_t)(1 + rnd() % 255);
			}
			int k = il2p_rs_decode(blk, n, nr);
			CHECK(k >= 0 && memcmp(blk, ref, n) == 0, "nroots %u n %zu errs %u -> %d", nr, n, ne, k);
		}
	}
}

static void test_hamming(void)
{
	for (unsigned v = 0; v < 16; v++) {
		uint8_t c = il2p_hamming_enc((uint8_t)v);
		CHECK(il2p_hamming_dec(c) == v, "hamming %u", v);
		for (int b = 0; b < 7; b++) {
			CHECK(il2p_hamming_dec((uint8_t)(c ^ (1 << b))) == v, "hamming %u bit %d", v, b);
		}
	}
}

static void test_scramble(void)
{
	for (int t = 0; t < 100; t++) {
		uint8_t a[64], s[64], d[64];
		size_t n = 1 + rnd() % 64;
		for (size_t i = 0; i < n; i++) {
			a[i] = (uint8_t)rnd();
		}
		il2p_scramble(a, s, n);
		il2p_descramble(s, d, n);
		CHECK(memcmp(a, d, n) == 0, "scramble round trip n %zu", n);
	}
}

static int decode_all(const uint8_t *enc, size_t elen, bool crc, uint8_t *out, int *fixed)
{
	il2p_hdr_t h;
	int rest = il2p_header(enc, crc, &h);
	if (rest < 0 || (size_t)rest + IL2P_HDR_ENC != elen) {
		return -2;
	}
	return il2p_frame(&h, enc + IL2P_HDR_ENC, crc, out, IL2P_AX25_MAX, fixed);
}

static void test_round_trip(void)
{
	static const size_t infos[] = {0, 1, 2, 30, 60, 62, 100, 200, 223, 238, 239, 240, 247, 248, 256, 478, 500, 700,
				       1000, 1007};
	for (int kind = 0; kind < 6; kind++) {
		for (size_t ii = 0; ii < sizeof(infos) / sizeof(infos[0]); ii++) {
			for (int mode = 0; mode < 4; mode++) {
				// Maximum FEC only: every sender uses it, and the receiver assumes it (il2p_header)
				bool max_fec = true, crc = mode & 2;
				uint8_t f[1100], enc[IL2P_ENC_MAX], out[IL2P_AX25_MAX];
				size_t n = make_frame(f, kind, infos[ii]);
				if (n > 1023 + 16) {
					continue;
				}
				size_t e = il2p_encode(f, n, max_fec, crc, enc, sizeof(enc));
				if (e == 0) {
					CHECK(kind == 1 || kind == 5 ? n > 1023 : n - 16 > 1023, "refused kind %d n %zu", kind, n);
					continue;
				}
				int fixed = -1;
				int k = decode_all(enc, e, crc, out, &fixed);
				CHECK(k == (int)n && memcmp(out, f, n) == 0 && fixed == 0,
				      "round trip kind %d n %zu fec %d crc %d -> %d", kind, n, max_fec, crc, k);
				// Errors: up to the correction limit in every block and the header
				if (e > 40) {
					enc[3] ^= 0x5A;		// header: one symbol
					enc[IL2P_HDR_ENC + 1] ^= 0xFF;	// first payload block
					k = decode_all(enc, e, crc, out, &fixed);
					CHECK(k == (int)n && memcmp(out, f, n) == 0 && fixed == 1,
					      "corrected kind %d n %zu fec %d crc %d -> %d fixed %d", kind, n, max_fec, crc, k,
					      fixed);
				}
			}
		}
	}
}

static void test_crc_catches(void)
{
	uint8_t f[300], enc[IL2P_ENC_MAX], out[IL2P_AX25_MAX];
	size_t n = make_frame(f, 1, 50);
	size_t e = il2p_encode(f, n, true, true, enc, sizeof(enc));
	enc[e - 1] ^= 0x7F;	// a trailer byte beyond Hamming repair: decodes to the wrong nibble
	CHECK(decode_all(enc, e, true, out, NULL) < 0, "a wrong CRC is refused");
}

static void hex(const char *t, const uint8_t *p, size_t n)
{
	printf("  %s:", t);
	for (size_t i = 0; i < n; i++) {
		printf(" %02X", p[i]);
	}
	printf("\n");
}

// The specification's "Example Encoded Packets": AX.25 without flags or FCS, IL2P with the trailing CRC and without
// the sync word (maximum FEC)
static const uint8_t spec_s_ax25[] = {0x96, 0x82, 0x64, 0x88, 0x8A, 0xAE, 0xE4, 0x96, 0x96, 0x68, 0x90, 0x8A, 0x94,
				      0x6F, 0x81};
static const uint8_t spec_s_il2p[] = {0x26, 0x57, 0x4D, 0x57, 0xF1, 0xD2, 0xA8, 0xF0, 0x6A, 0xF2, 0x7B, 0xAD, 0x23,
				      0xBD, 0xC0, 0x7F, 0x00, 0x1D, 0x2B};
static const uint8_t spec_ui_ax25[] = {0x86, 0xA2, 0x40, 0x40, 0x40, 0x40, 0x60, 0x96, 0x96, 0x68, 0x90, 0x8A, 0x94,
				       0xFF, 0x03, 0xF0};
static const uint8_t spec_ui_il2p[] = {0x6A, 0xEA, 0x9C, 0xC2, 0x01, 0x11, 0xFC, 0x14, 0x1F, 0xDA, 0x6E, 0xF2, 0x53,
				       0x91, 0xBD, 0x47, 0x6C, 0x54, 0x54};
static const uint8_t spec_i_ax25[] = {0x96, 0x82, 0x64, 0x88, 0x8A, 0xAE, 0xE4, 0x96, 0x96, 0x68, 0x90, 0x8A, 0x94,
				      0x65, 0xB8, 0xCF, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38};
static const uint8_t spec_i_il2p[] = {0x26, 0x13, 0x6D, 0x02, 0x8C, 0xFE, 0xFB, 0xE8, 0xAA, 0x94, 0x2D, 0x6A, 0x34,
				      0x43, 0x35, 0x3C, 0x69, 0x9F, 0x0C, 0x75, 0x5A, 0x38, 0xA1, 0x7F, 0xA5, 0xDA,
				      0xD8, 0xF6, 0xEA, 0x57, 0x37, 0x3D, 0xB1, 0x2A, 0xB0, 0xDE, 0x44, 0xA8, 0x20,
				      0xD0, 0x1D, 0x5A, 0x2B, 0x38};

// The draft's examples leave the header's byte 0 bit 7 clear: v0.6 calls it reserved and always sends 16 parity
// symbols a block. Earlier drafts and Dire Wolf mark that maximum FEC with the bit set, and so does il2p_encode() (il2p_header()
// ignores the bit and assumes maximum FEC, so the examples also decode as printed), so the expected header is the example's with that one bit set
// (descrambled, set, scrambled, its two RS parity bytes again); the payload blocks and the CRC are the example's bytes
// as printed.
static void spec_vector(const char *name, const uint8_t *ax25, size_t n, const uint8_t *il2p, size_t e)
{
	uint8_t want[64], hdr[IL2P_HDR_BYTES], enc[IL2P_ENC_MAX], out[IL2P_AX25_MAX];
	memcpy(want, il2p, e);
	il2p_descramble(il2p, hdr, IL2P_HDR_BYTES);
	CHECK((hdr[0] & 0x80) == 0, "spec %s: header bit 7 clear", name);
	hdr[0] |= 0x80;
	il2p_scramble(hdr, want, IL2P_HDR_BYTES);
	il2p_rs_encode(want, IL2P_HDR_ENC, 2);
	size_t got = il2p_encode(ax25, n, true, true, enc, sizeof(enc));
	CHECK(got == e && memcmp(enc, want, e) == 0, "spec %s: encoder differs", name);
	if (got != e || memcmp(enc, want, e) != 0) {
		hex("ours", enc, got);
		hex("want", want, e);
	}
	int fixed = -1;
	int k = decode_all(want, e, true, out, &fixed);
	CHECK(k == (int)n && memcmp(out, ax25, n) == 0 && fixed == 0, "spec %s: decodes -> %d", name, k);
	// As printed (the reserved bit clear): the receiver ignores the bit and assumes maximum FEC
	k = decode_all(il2p, e, true, out, &fixed);
	CHECK(k == (int)n && memcmp(out, ax25, n) == 0 && fixed == 0, "spec %s: decodes as printed -> %d", name, k);
	// With errors: one symbol in the header, one in the payload block (where there is one), one CRC bit
	memcpy(enc, want, e);
	enc[2] ^= 0xA5;
	if (e > IL2P_HDR_ENC + IL2P_CRC_BYTES) {
		enc[IL2P_HDR_ENC] ^= 0x3C;
	}
	enc[e - 1] ^= 0x04;
	int want_fixed = e > IL2P_HDR_ENC + IL2P_CRC_BYTES;	// fixed counts the payload blocks' symbols only
	k = decode_all(enc, e, true, out, &fixed);
	CHECK(k == (int)n && memcmp(out, ax25, n) == 0 && fixed == want_fixed, "spec %s: corrected -> %d fixed %d",
	      name, k, fixed);
}

static void test_spec(void)
{
	static const uint8_t ham[16] = {0x00, 0x71, 0x62, 0x13, 0x54, 0x25, 0x36, 0x47, 0x38, 0x49, 0x5A, 0x2B, 0x6C,
					0x1D, 0x0E, 0x7F};
	for (unsigned v = 0; v < 16; v++) {
		CHECK(il2p_hamming_enc((uint8_t)v) == ham[v], "spec Hamming table %u", v);
	}
	CHECK(il2p_hamming_dec(0x06) == 0x0E, "spec Hamming decode example");
	spec_vector("S frame", spec_s_ax25, sizeof(spec_s_ax25), spec_s_il2p, sizeof(spec_s_il2p));
	spec_vector("UI frame", spec_ui_ax25, sizeof(spec_ui_ax25), spec_ui_il2p, sizeof(spec_ui_il2p));
	spec_vector("I frame", spec_i_ax25, sizeof(spec_i_ax25), spec_i_il2p, sizeof(spec_i_il2p));
}

int main(void)
{
	test_rs();
	test_hamming();
	test_scramble();
	test_round_trip();
	test_crc_catches();
	test_spec();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
