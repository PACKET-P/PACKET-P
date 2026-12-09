// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// QPSK 3600's receiver on the radio's CPU (CK803S) under QEMU's instruction plugin (tests/csky/run_qpsk.sh): one
// second at 8 kHz of QPSK bursts back to back (SIG 1) or of noise (SIG 0). RX 0 makes the input only (the baseline),
// RX 1 runs pkt_qpsk_rx on it
#include <string.h>

#include "core/pkt/pkt_qpsk.h"

#define RATE	8000u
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
static int32_t noise(void)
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
	static uint8_t f[120], burst[400];
	unsigned nf = 0;
	size_t n = 0;
	while (SIG && n + 2600u < RATE) {
		for (size_t i = 0; i < sizeof(f); i++) {
			f[i] = (uint8_t)(0x41u + (i + nf) % 26u) << 1;
		}
		f[13] |= 1u;
		f[14] = 0x03;
		f[15] = 0xF0;
		size_t fl = 60u + 10u * (nf % 5u);
		const uint8_t *fp[1] = {f};
		size_t nb = pkt_il2p_burst(fp, &fl, 1, PKT_QPSK_PREAMBLE, 22, 4, burst, sizeof(burst));
		pkt_qpsk_tx_t t;
		pkt_qpsk_tx_start(&t, burst, nb, 8000);
		size_t k;
		while ((k = pkt_qpsk_tx_pcm(&t, pcm + n, RATE - n < 256 ? RATE - n : 256)) != 0) {
			n += k;
		}
		for (size_t j = 0; j < 400 && n < RATE; j++) {
			pcm[n++] = (int16_t)noise();
		}
		nf++;
	}
	for (; n < RATE; n++) {
		pcm[n] = (int16_t)noise();
	}
	for (size_t i = 0; i < RATE; i++) {
		pcm[i] = (int16_t)(pcm[i] + noise() / 8);
	}
	return nf;
}

int main(void)
{
	static pkt_qpsk_rx_t r;
	unsigned sent = make_input();
	if (RX == 0) {
		return pcm[RATE / 2] == 12345;
	}
	pkt_qpsk_rx_init(&r, on_frame, NULL);
	for (uint32_t at = 0; at < RATE; at += 160) {
		pkt_qpsk_rx(&r, pcm + at, 160);
	}
	return SIG ? frames != sent : frames != 0;
}
