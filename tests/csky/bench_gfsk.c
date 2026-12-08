// The 9600 GFSK tap receiver's cost on the radio's CPU (CK803S) under QEMU, counted by its instruction plugin
// (tests/csky/run.sh): one second of the 24 kHz copy, G3RUH bursts or noise, through pkt_gfsk with IL2P (9600GI)
// or G3RUH's HDLC (9600G). RX = 0 makes the input only, the baseline the others are measured against.
//   RX 0 none, 1 IL2P, 2 G3RUH; SIG 1 G3RUH bursts back to back, 0 noise
#include <string.h>

#include "core/pkt/pkt_g3ruh.h"

#define RATE	24000u
static int16_t pcm[RATE];
static uint32_t frames;

static void on_frame(const uint8_t *ax25, size_t n, void *ctx)
{
	(void)ax25;
	(void)n;
	(void)ctx;
	frames++;
}

static uint32_t lcg = 1;
static int32_t noise(void)	// about 230 counts rms: four uniforms summed
{
	int32_t s = 0;
	for (int i = 0; i < 4; i++) {
		lcg = lcg * 1103515245u + 12345u;
		s += (int32_t)((lcg >> 16) & 0x3FFu) - 512;
	}
	return s / 2;
}

static unsigned make_input(void)
{
	static uint8_t sy[1536], f[200];
	unsigned nf = 0;
	size_t n = 0;
	while (SIG && n + 2000u < RATE) {
		for (size_t i = 0; i < sizeof(f); i++) {
			f[i] = (uint8_t)(0x41u + (i + nf) % 26u) << 1;
		}
		f[13] |= 1u;
		f[14] = 0x03;
		f[15] = 0xF0;
		size_t fl = 60u + 20u * (nf % 7u);
		const uint8_t *fp[1] = {f};
		size_t ns = pkt_g3ruh_tx_build(fp, &fl, 1, 20, sy, sizeof(sy));
		// 2.5 samples a bit, each the bit-long average of the +-3000-count levels around it (ten points)
		for (size_t k = 0; k * 4u < (ns + 4u) * 10u && n < RATE; k++, n++) {
			int32_t acc = 0;
			for (int j = 0; j < 10; j++) {
				int32_t t10 = (int32_t)(k * 4u) - 5 + j;	// tenths of a bit
				int32_t b = t10 / 10;
				if (t10 >= 0 && (size_t)b < ns) {
					acc += ((sy[b >> 2] >> (6 - 2 * (b & 3))) & 3) == 1 ? 3000 : -3000;
				}
			}
			pcm[n] = (int16_t)(acc / 10 + noise());
		}
		nf++;
	}
	for (; n < RATE; n++) {
		pcm[n] = (int16_t)noise();
	}
	return nf;
}

int main(void)
{
	static pkt_gfsk_rx_t r;
	unsigned sent = make_input();
	if (RX == 0) {
		return pcm[RATE / 2] == 12345;	// keep the input
	}
	if (RX == 1) {
		pkt_gfsk_rx_init_baud(&r, PKT_GFSK9600_BAUD, on_frame, NULL);
	} else {
		pkt_gfsk_rx_init_g3ruh(&r, on_frame, NULL);
	}
	for (uint32_t at = 0; at < RATE; at += 128) {	// the radio reads the tap 128 samples at a time
		pkt_gfsk_rx(&r, pcm + at, 128);
	}
	// G3RUH must have every burst back; IL2P none of them (they aren't IL2P)
	return RX == 2 ? frames != sent : frames != 0;
}
