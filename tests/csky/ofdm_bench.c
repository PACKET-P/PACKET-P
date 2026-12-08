// OFDM-FM on the CK803 (XuanTie QEMU, instruction counts by its insn plugin): tests/csky/ofdm_bench.sh builds
// this once per MODE and takes differences of the totals.
//   MODE 0: set-up only (fill the audio buffer with noise)
//   MODE 1: + transmit the bursts into the buffer
//   MODE 2: + receive the buffer (bursts in noise): the full receive cost
//   MODE 3: set-up + receive noise alone (no bursts): the sync search's cost
// main returns the frames decoded (MODE 2: 2), which the exit device reports.
#include <stdint.h>
#include <string.h>

#include "pkt_ofdm.h"

#ifndef MODE
#define MODE 2
#endif

#define AUDIO	(24000 * 3 / 2)	// 1.5 s at 24 kHz
static int16_t audio[AUDIO];
static pkt_ofdm_tx_t tx;
static pkt_ofdm_rx_t rx;
static int frames;

static void on_frame(const uint8_t *p, size_t n, void *ctx)
{
	(void)p;
	(void)n;
	(void)ctx;
	frames++;
}

static uint32_t lcg = 12345;
static int16_t noise(void)
{
	lcg = lcg * 1664525u + 1013904223u;
	return (int16_t)((int32_t)(lcg >> 16 & 0x1FF) - 256);	// +-256 counts, ~30 dB under the bursts
}

int main(void)
{
	for (int i = 0; i < AUDIO; i++) {
		audio[i] = noise();
	}
#if MODE == 1 || MODE == 2
	// a 400-byte frame (10 symbols with 2 of lead-in) and a 100-byte one (6), 6k-fast
	static uint8_t f[400];
	for (int i = 0; i < 400; i++) {
		f[i] = (uint8_t)(i * 7 + 3);
	}
	size_t at = 2400;
	for (int k = 0; k < 2; k++) {
		pkt_ofdm_tx_start(&tx, PKT_OFDM_6K_FAST, f, k ? 100 : 400, 26000, 2);
		int16_t b[256];
		size_t n;
		while ((n = pkt_ofdm_tx_pcm(&tx, b, 256)) > 0) {
			for (size_t i = 0; i < n && at < AUDIO; i++) {
				audio[at++] += b[i];
			}
		}
		at += 4800;
	}
#endif
#if MODE >= 2
	pkt_ofdm_rx_init(&rx, on_frame, 0);
	for (int i = 0; i < AUDIO; i += 240) {	// 10 ms blocks
		pkt_ofdm_rx(&rx, audio + i, 240);
	}
#endif
	return frames;
}
