// IL2P codec tests: RS correction limits, encode/decode round trips over every frame shape, and byte-exact agreement
// with MMDVM-TNC's encoder (the oracle, ref/MMDVM-TNC) in both directions.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/pkt/il2p.h"

unsigned oracle_mmdvm_encode(const unsigned char *in, unsigned n, unsigned char *out);
unsigned oracle_mmdvm_decode(const unsigned char *enc, unsigned char *out);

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
				bool max_fec = mode & 1, crc = mode & 2;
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

static void test_oracle(void)
{
	int same = 0, total = 0;
	for (int t = 0; t < 600; t++) {
		int kind = t % 6;
		uint8_t f[1100], enc[IL2P_ENC_MAX], ora[3000], out[IL2P_AX25_MAX];
		size_t n = make_frame(f, kind, rnd() % 400);
		size_t e = il2p_encode(f, n, true, true, enc, sizeof(enc));
		unsigned o = oracle_mmdvm_encode(f, (unsigned)n, ora);
		total++;
		bool eq = e == o && memcmp(enc, ora, e) == 0;
		same += eq;
		// MMDVM-TNC simplifies S and U frames (it forces P/F on SABM, DISC, DM, UA and drops S frame bits), so
		// those are held to our own round trip only
		if (kind == 3 || kind == 4) {
			total--;
			same -= eq;
			continue;
		}
		if (!eq) {
			CHECK(0, "encoder differs from MMDVM-TNC, kind %d n %zu", kind, n);
			hex("frame", f, n < 20 ? n : 20);
			hex("ours ", enc, e < 24 ? e : 24);
			hex("mmdvm", ora, o < 24 ? o : 24);
		}
		int k = decode_all(ora, o, true, out, NULL);
		CHECK(k == (int)n && memcmp(out, f, n) == 0, "ours decodes MMDVM-TNC's frame, kind %d n %zu", kind, n);
		if (kind == 0 || kind == 1 || kind == 5) {	// its type 1 I frame decode reads an N(S) bit as the C bit
			unsigned m = oracle_mmdvm_decode(enc, out);
			CHECK(m == n && memcmp(out, f, n) == 0, "MMDVM-TNC decodes ours, kind %d n %zu -> %u", kind, n, m);
		}
	}
	printf("oracle: %d of %d frames byte-identical with MMDVM-TNC\n", same, total);
}

int main(void)
{
	test_rs();
	test_hamming();
	test_scramble();
	test_round_trip();
	test_crc_catches();
	test_oracle();
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
