// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Decode 8-bit samples (the radio's debug link tap: int16 >> 8, 8 kHz) through RadioFoundry's air_softmodem and
// air_framer with a pkt air mode on top: what an air session's receive would make of a capture.
// Usage: decode_air_s8 FILE gfsk|c4fsk [counts_per_khz...]  -> frames decoded for each counts_per_khz (0 = unknown)
//        decode_air_s8 FILE c4tap  -> the same capture through pkt_gfsk's 4-level receiver at 8 kHz
// A FILE ending in .s16 holds 16-bit little-endian samples (the tap's full width) instead
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/air/air_framer.h"
#include "core/air/air_softmodem.h"
#include "core/pkt/pkt_air.h"
#include "core/pkt/pkt_gfsk.h"

static air_framer_t fr;
static uint8_t fbuf[(PKT_AIR_BUF_SYMS + 3) / 4];
static pkt_air_rx_t prx;
static int frames;

static void on_frame(const uint8_t *p, size_t n, void *ctx)
{
	(void)ctx;
	frames++;
	printf("    frame %zu bytes: ", n);
	for (size_t i = 16; i < n && i < 60; i++) putchar(p[i] >= 32 && p[i] < 127 ? p[i] : '.');
	putchar('\n');
}

static void on_chunk(const air_chunk_t *c, void *ctx)
{
	(void)ctx;
	air_framer_rx(&fr, c);
}

int main(int argc, char **argv)
{
	if (argc < 3) return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f) return 2;
	static int8_t raw[800000];
	static int16_t s[400000];
	size_t n = fread(raw, 1, sizeof(raw), f);
	fclose(f);
	size_t L = strlen(argv[1]);
	if (L > 4 && strcmp(argv[1] + L - 4, ".s16") == 0) {
		n /= 2;
		for (size_t i = 0; i < n; i++) s[i] = (int16_t)((uint8_t)raw[2 * i] | ((uint8_t)raw[2 * i + 1] << 8));
	} else {
		for (size_t i = 0; i < n; i++) s[i] = (int16_t)(raw[i] * 256);
	}
	if (strcmp(argv[2], "c4tap") == 0) {
		// pkt_gfsk's 4-level receiver at 8 kHz instead (the 9600CI candidate, docs/FSK-RX-CPU.md)
		static pkt_gfsk_rx_t g;
		pkt_gfsk_rx_init_c4_4800(&g, on_frame, NULL);
		for (size_t at = 0; at < n; at += 128) {
			pkt_gfsk_rx(&g, s + at, n - at < 128 ? n - at : 128);
		}
		printf("c4tap: %d frames (syncs %u, bad headers %u, bad frames %u, RS fixed %u)\n", frames,
		       (unsigned)g.il2p.syncs, (unsigned)g.il2p.bad_headers, (unsigned)g.il2p.bad_frames,
		       (unsigned)g.il2p.fixed);
		return 0;
	}
	const air_mode_t *m = strcmp(argv[2], "c4fsk") == 0 ? &pkt_air_c4fsk9600 : &pkt_air_gfsk4800;
	for (int ai = 3; ai < argc || ai == 3; ai++) {
		uint16_t cpk = argc > ai ? (uint16_t)atoi(argv[ai]) : 0;
		static air_softmodem_t sm;
		frames = 0;
		pkt_air_rx_init(&prx, on_frame, NULL);
		air_framer_init(&fr, m, &prx, fbuf, NULL, PKT_AIR_BUF_SYMS);
		if (!air_softmodem_rx_open(&sm, &m->profile, 8000, cpk, 0, on_chunk, NULL)) {
			printf("softmodem refused the profile\n");
			return 1;
		}
		uint32_t t = 0x10000000u;
		for (size_t at = 0; at < n; at += 256) {
			uint16_t k = (uint16_t)(n - at < 256 ? n - at : 256);
			air_softmodem_rx(&sm, s + at, k, t + (uint32_t)at * 125u);
		}
		printf("cpk=%u: %d frames (syncs %u, bad headers %u, bad frames %u, inverted %u, RS fixed %u)\n", cpk,
		       frames, prx.syncs, prx.bad_headers, prx.bad_frames, prx.inverted, prx.fixed);
		if (argc <= 3) break;
	}
	return 0;
}
