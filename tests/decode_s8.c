// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Decode 8-bit samples (the radio's debug link tap: int16 >> 8, 8 kHz) with pkt_gfsk_rx, optionally undoing a
// first-order de-emphasis first: y[n] = x[n] - a x[n-1] (a in 0..1, a "pre-emphasis" with its zero at
// fs/2pi * -ln(a)). Usage: decode_s8 FILE [a...]  -> frames decoded for each a
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pkt_gfsk.h"

static int frames;
static void on_frame(const uint8_t *p, size_t n, void *ctx)
{
	(void)ctx;
	frames++;
	printf("    frame %zu bytes: ", n);
	for (size_t i = 16; i < n && i < 60; i++) putchar(p[i] >= 32 && p[i] < 127 ? p[i] : '.');
	putchar('\n');
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	if (!f) return 2;
	static int8_t raw[400000];
	size_t n = fread(raw, 1, sizeof(raw), f);
	fclose(f);
	for (int ai = 2; ai < argc || ai == 2; ai++) {
		double a = argc > ai ? atof(argv[ai]) : 0.0;
		static int16_t s[400000];
		double prev = 0;
		for (size_t i = 0; i < n; i++) {
			double x = raw[i] * 256.0;
			double y = (x - a * prev) / (1.0 - a + 1e-9) * (a > 0 ? (1.0 - a) * 2.0 : 1.0);
			prev = x;
			s[i] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
		}
		static pkt_gfsk_rx_t rx;
		frames = 0;
		pkt_gfsk_rx_init(&rx, on_frame, NULL);
		pkt_gfsk_rx(&rx, s, n);
		printf("a=%.2f: %d frames (syncs %u, bad headers %u, bad frames %u)\n", a, frames, rx.il2p.syncs,
		       rx.il2p.bad_headers, rx.il2p.bad_frames);
		if (argc <= 2) break;
	}
	return 0;
}
