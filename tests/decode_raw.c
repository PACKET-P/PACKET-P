// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Decode raw 8 kHz mono s16 (stdin) with one of our receivers and print each frame as SRC>DST:info.
//   decode_raw gfsk|gfsk9600|g3ruh|qpsk|c4fsk|afsk|c4fsk19200|c4fsk19200sm < audio.s16 (8 kHz; gfsk9600, g3ruh and
//   c4fsk19200 at 24 kHz: c4fsk19200 is the radio's 4-level pkt_gfsk receiver, c4fsk19200sm the soft modem; g3ruh is
//   9600 GFSK AX.25, NinoTNC mode 0)
// tools/corpus_check.py feeds it the reference recordings (pdn-soundmodem's NinoTNC and QtSoundModem corpus).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/air/air_framer.h"
#include "core/air/air_softmodem.h"
#include "core/pkt/pkt_air.h"
#include "core/pkt/pkt_gfsk.h"
#include "core/pkt/pkt_g3ruh.h"
#include "core/pkt/pkt_qpsk.h"
#include "core/pkt/pkt_afsk_il2p.h"
#include "aprs/afsk.h"

static unsigned frames;

static void addr(const uint8_t *a)
{
	for (int i = 0; i < 6 && a[i] != 0x40; i++) {
		putchar(a[i] >> 1);
	}
	int ssid = (a[6] >> 1) & 15;
	if (ssid) {
		printf("-%d", ssid);
	}
}

static void on_frame(const uint8_t *f, size_t n, void *ctx)
{
	(void)ctx;
	frames++;
	if (n < 16) {
		printf("frame %zu bytes\n", n);
		return;
	}
	addr(f + 7);
	putchar('>');
	addr(f);
	size_t at = 14;
	while (!(f[at - 1] & 1) && at + 7 <= n) {
		putchar(',');
		addr(f + at);
		at += 7;
	}
	at += 2;	// control, PID
	putchar(':');
	for (; at < n; at++) {
		putchar(f[at] >= 32 && f[at] < 127 ? f[at] : '.');
	}
	putchar('\n');
}

static air_framer_t fr;
static uint8_t fbuf[(PKT_AIR_BUF_SYMS + 3) / 4];
static void on_chunk(const air_chunk_t *c, void *ctx)
{
	(void)ctx;
	air_framer_rx(&fr, c);
}

int main(int argc, char **argv)
{
	static pkt_gfsk_rx_t g;
	static pkt_qpsk_rx_t q;
	static pkt_air_rx_t a;
	static air_softmodem_t sm;
	if (argc != 2) {
		fprintf(stderr, "usage: decode_raw gfsk|gfsk9600|g3ruh|qpsk|c4fsk|afsk|c4fsk19200|c4fsk19200sm < audio.s16\n");
		return 2;
	}
	bool g96 = !strcmp(argv[1], "gfsk9600");
	bool c19 = !strcmp(argv[1], "c4fsk19200"), c19sm = !strcmp(argv[1], "c4fsk19200sm");
	bool ruh = !strcmp(argv[1], "g3ruh");
	int mode = !strcmp(argv[1], "gfsk") || g96 || c19 || ruh ? 0 : c19sm ? 2 : !strcmp(argv[1], "qpsk") ? 1 : !strcmp(argv[1], "c4fsk") ? 2 :
		   !strcmp(argv[1], "afsk") ? 3 : -1;
	static afsk_demod_t ad;
	static pkt_afsk_il2p_rx_t ar;
	afsk_demod_init(&ad, 8000, NULL, NULL);
	pkt_afsk_il2p_rx_init(&ar, on_frame, NULL, &ad.bit_hold);
	ad.bit_fn = pkt_afsk_il2p_bit;
	ad.bit_ctx = &ar;
	if (mode < 0) {
		return 2;
	}
	pkt_gfsk_rx_init_baud(&g, g96 ? PKT_GFSK9600_BAUD : PKT_GFSK_BAUD, on_frame, NULL);
	if (c19) {
		pkt_gfsk_rx_init_c4(&g, on_frame, NULL);
	}
	if (ruh) {
		pkt_gfsk_rx_init_g3ruh(&g, on_frame, NULL);
	}
	pkt_qpsk_rx_init(&q, on_frame, NULL);
	pkt_air_rx_init(&a, on_frame, NULL);
	const air_mode_t *am = c19sm ? &pkt_air_c4fsk19200 : &pkt_air_c4fsk9600;
	uint32_t rate = c19sm ? 24000u : 8000u;
	air_framer_init(&fr, am, &a, fbuf, NULL, PKT_AIR_BUF_SYMS);
	air_softmodem_rx_open(&sm, &am->profile, rate, 0, 0, on_chunk, NULL);
	int16_t buf[256];
	size_t k;
	uint32_t t = 0;
	while ((k = fread(buf, 2, 256, stdin)) > 0) {
		if (mode == 0) {
			pkt_gfsk_rx(&g, buf, k);
		} else if (mode == 1) {
			pkt_qpsk_rx(&q, buf, k);
		} else if (mode == 3) {
			afsk_demod(&ad, buf, k);
		} else {
			air_softmodem_rx(&sm, buf, (uint16_t)k, t);
		}
		t += (uint32_t)((uint64_t)k * 1000000u / rate);
	}
	if (ruh) {
		const pkt_g3ruh_rx_t *h = pkt_gfsk_g3ruh(&g);
		printf("frames: %u (flag runs %u bad frames %u preamble flag pairs %u)\n", frames, (unsigned)h->syncs,
		       (unsigned)h->bad_frames, (unsigned)g.pre_hits);
		return 0;
	}
	const pkt_il2p_rx_t *il = mode == 1 ? &q.il2p : &g.il2p;	// QPSK's own IL2P layer, else the GFSK one's
	printf("frames: %u (syncs %u bad headers %u bad frames %u fixed %u; air: syncs %u bad headers %u bad %u)\n",
	       frames, il->syncs, il->bad_headers, il->bad_frames, il->fixed, a.syncs, a.bad_headers, a.bad_frames);
	return 0;
}
