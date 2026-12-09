// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The tap receivers' cost on the radio's CPU (CK803S) under QEMU, counted by its instruction plugin (tests/csky/run.sh):
// one second of the copy, bursts or noise, through pkt_gfsk as each mode runs it. RX = 0 (24 kHz) and 5 (8 kHz) make
// the input only, the baselines the others are measured against.
//   RX 1 9600GI (IL2P), 2 9600G (G3RUH), 3 19200CI (4 levels), all at 24 kHz; 4 4800GI at 8 kHz; 6 C4FSK 9600 at
//   8 kHz (pkt_gfsk_rx_init_c4_4800, the 9600CI candidate); 7 9600CI as the radio receives it now (the air session's
//   soft modem and framer, RadioFoundry's core/air with the patches)
//   SIG 1 bursts back to back (+-3000 counts outer), 0 noise
#include <string.h>

#include "core/pkt/il2p.h"
#include "core/pkt/pkt_g3ruh.h"
#if RX == 7
#include "core/air/air_framer.h"
#include "core/air/air_softmodem.h"
#include "core/pkt/pkt_air.h"

static air_framer_t fr;
static uint8_t fbuf[(PKT_AIR_BUF_SYMS + 3) / 4];
static pkt_air_rx_t prx;
static void on_chunk(const air_chunk_t *c, void *ctx)
{
	(void)ctx;
	air_framer_rx(&fr, c);
}
#endif

#if RX >= 4
#define RATE	8000u
#define BAUD	4800u
#else
#define RATE	24000u
#define BAUD	9600u
#endif
#define STEP10	(10u * BAUD * 2u / RATE)	// tenths of a symbol a sample, x 2 (8, or 12 at 4800 from 8 kHz)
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

// Symbol k's level in counts
static uint8_t sy[1536];
static size_t ns;
static int32_t level(size_t k)
{
#if RX == 2
	return ((sy[k >> 2] >> (6 - 2 * (k & 3))) & 3) == 1 ? 3000 : -3000;	// air_syms: 2-level symbols
#elif RX == 3 || RX == 6 || RX == 7
	static const int16_t lv[4] = {1000, 3000, -1000, -3000};	// dibits 00 +1, 01 +3, 10 -1, 11 -3
	return lv[(sy[k >> 2] >> (6 - 2 * (k & 3))) & 3];
#else
	return (sy[k >> 3] >> (7 - (k & 7))) & 1 ? 3000 : -3000;	// IL2P burst bits, MSB first
#endif
}

static size_t build(const uint8_t *f, size_t fl)
{
	const uint8_t *fp[1] = {f};
#if RX == 2
	return pkt_g3ruh_tx_build(fp, &fl, 1, 20, sy, sizeof(sy));
#elif RX == 3 || RX == 6 || RX == 7
	size_t at = 0;
	memset(sy, 0x77, 24);	// 48 outer symbols
	at = 24;
	sy[at++] = 0x5D;
	sy[at++] = 0x57;
	sy[at++] = 0xDF;
	sy[at++] = 0x7F;
	at += il2p_encode(f, fl, true, true, sy + at, sizeof(sy) - at - 4);
	memset(sy + at, 0x77, 4);
	return (at + 4) * 4u;
#else
	size_t nb = pkt_il2p_burst(fp, &fl, 1, PKT_GFSK_PREAMBLE, 12, 2, sy, sizeof(sy));
	return nb * 8u;
#endif
}

static unsigned make_input(void)
{
	static uint8_t f[200];
	unsigned nf = 0;
	size_t n = 0;
	while (SIG) {
		for (size_t i = 0; i < sizeof(f); i++) {
			f[i] = (uint8_t)(0x41u + (i + nf) % 26u) << 1;
		}
		f[13] |= 1u;
		f[14] = 0x03;
		f[15] = 0xF0;
		size_t fl = 60u + 20u * (nf % 7u);
		ns = build(f, fl);
		if (n + (ns + 4u) * 20u / STEP10 + 1u > RATE) {
			break;	// only whole bursts
		}
		// Each sample the symbol-long average of the levels around it (ten points)
		for (size_t k = 0; k * STEP10 < (ns + 4u) * 20u && n < RATE; k++, n++) {
			int32_t acc = 0;
			for (int j = 0; j < 10; j++) {
				int32_t t10 = (int32_t)(k * STEP10 / 2u) - 5 + j;	// tenths of a symbol
				int32_t b = t10 / 10;
				if (t10 >= 0 && (size_t)b < ns) {
					acc += level((size_t)b);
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
	if (RX == 0 || RX == 5) {
		return pcm[RATE / 2] == 12345;	// keep the input
	}
#if RX == 7
	// 9600CI as the radio receives it today: the air session's soft modem and framer (RadioFoundry's, -Os, flash)
	static air_softmodem_t sm;
	pkt_air_rx_init(&prx, on_frame, NULL);
	air_framer_init(&fr, &pkt_air_c4fsk9600, &prx, fbuf, NULL, PKT_AIR_BUF_SYMS);
	if (!air_softmodem_rx_open(&sm, &pkt_air_c4fsk9600.profile, RATE, 1200, on_chunk, NULL)) {
		return 1;
	}
	for (uint32_t at = 0; at < RATE; at += 256) {	// the copy's halves
		air_softmodem_rx(&sm, pcm + at, (uint16_t)(RATE - at < 256 ? RATE - at : 256), 0x10000000u + at * 125u);
	}
	(void)r;
#elif RX == 1
	pkt_gfsk_rx_init_baud(&r, PKT_GFSK9600_BAUD, on_frame, NULL);
#elif RX == 2
	pkt_gfsk_rx_init_g3ruh(&r, on_frame, NULL);
#elif RX == 3
	pkt_gfsk_rx_init_c4(&r, on_frame, NULL);
#elif RX == 6
	pkt_gfsk_rx_init_c4_4800(&r, on_frame, NULL);
#else
	pkt_gfsk_rx_init(&r, on_frame, NULL);
#endif
#if RX != 7
	for (uint32_t at = 0; at < RATE; at += 128) {	// the radio reads the tap 128 samples at a time
		pkt_gfsk_rx(&r, pcm + at, RATE - at < 128 ? RATE - at : 128);
	}
#endif
	// Every burst back (19200CI: the box-shaped test signal isn't its channel, at least half), none from noise
	if (!SIG) {
		return frames != 0;
	}
	// (9600CI's soft modem: not checked, it reads few of these box-shaped bursts; its noise figure is the one that
	// counts, the listening cost)
	return RX == 7 ? 0 : RX == 3 || RX == 6 ? frames * 2u < sent : frames != sent;
}
