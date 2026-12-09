// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// 9600 GFSK AX.25, G3RUH (pkt_g3ruh.h)
#include "pkt_g3ruh.h"

#include <string.h>

_Static_assert(sizeof(pkt_g3ruh_rx_t) <= sizeof(((pkt_gfsk_rx_t *)0)->sink_mem),
	       "the G3RUH deframer lives in pkt_gfsk_rx_t's IL2P space");

static inline unsigned sym_bit(const uint8_t *p, size_t i)
{
	return (p[i >> 3] >> (i & 7u)) & 1u;	// hdlc.h's order: bit i is byte i / 8, bit i % 8
}

size_t pkt_g3ruh_tx_build(const uint8_t *const *frames, const size_t *lens, unsigned nframes, uint16_t preamble_ms,
			  uint8_t *syms, size_t bytes_max)
{
	// The HDLC bits (NRZI coded) in the buffer's back half, then scrambled and spread to a symbol each from the
	// front: symbol i lands in byte i / 4, bit i is read from half + i / 8, and the writes stay behind the reads
	// while there are 16 bits to spare (the encoder's two bytes short of the half)
	size_t half = bytes_max / 2u;
	if (half < 4u || nframes == 0) {
		return 0;
	}
	uint8_t *bits = syms + half;
	hdlc_enc_t e;
	hdlc_enc_init(&e, bits, bytes_max - half - 2u);
	bool ok = hdlc_enc_flags(&e, hdlc_flags_for_ms(preamble_ms, (uint16_t)PKT_G3RUH_BAUD, PKT_G3RUH_MIN_FLAGS));
	for (unsigned f = 0; ok && f < nframes; f++) {
		if (lens[f] + 2u > HDLC_BUF_MAX || lens[f] < HDLC_FRAME_MIN - 2u) {
			return 0;
		}
		ok = hdlc_enc_frame(&e, frames[f], lens[f]) &&
		     hdlc_enc_flags(&e, f + 1u < nframes ? PKT_G3RUH_GAP_FLAGS : PKT_G3RUH_TAIL_FLAGS);
	}
	if (!ok) {
		return 0;
	}
	uint32_t s = 0;
	for (size_t i = 0; i < e.nbits; i++) {
		unsigned b = pkt_g3ruh_scramble(&s, sym_bit(bits, i));
		unsigned sh = 6u - 2u * (i & 3u);
		syms[i >> 2] = (uint8_t)((syms[i >> 2] & ~(3u << sh)) | ((b ? 0x1u : 0x3u) << sh));
	}
	return e.nbits;
}

void pkt_g3ruh_rx_init(pkt_g3ruh_rx_t *g, pkt_frame_cb frame, void *ctx)
{
	memset(g, 0, sizeof(*g));
	hdlc_dec_init(&g->d);
	g->frame = frame;
	g->ctx = ctx;
}

unsigned pkt_g3ruh_rx_bit(void *p, unsigned bit)
{
	pkt_g3ruh_rx_t *g = p;
	hdlc_dec_t *d = &g->d;
	uint32_t fcs = d->fcs_errors, aborts = d->aborts, nb = d->nbits;
	size_t n = hdlc_dec_bit(d, pkt_g3ruh_descramble(&g->sr, bit) != 0);
	unsigned out = 0;
	if (g->since < 0xFFFFu) {
		g->since++;
	}
	// A frame from a real flag run that failed: the FCS, or broken off by seven 1s once it had a frame's length
	// (noise makes flags too, so a frame without a run before it isn't counted)
	if (g->run >= 2u && (d->fcs_errors != fcs || (d->aborts != aborts && nb >= 8u * HDLC_FRAME_MIN))) {
		g->bad_frames++;
	}
	if (n != 0) {
		g->frames++;
		if (n <= PKT_AX25_MAX && g->frame != NULL) {
			g->frame(d->buf, n, g->ctx);
		}
	}
	if (d->in_frame && d->nbits == 0) {	// a flag just ended (its last 0): hdlc.c restarts the frame there
		if (g->since == 8u) {
			if (g->run < 0xFFu && ++g->run == 2u) {
				g->syncs++;
			}
			out |= PKT_GFSK_SINK_PREAMBLE;	// two flags in a row: 16 bits noise seldom makes (DCD)
		} else {
			g->run = n != 0 ? 2u : 1u;	// after a good frame the burst goes on (frames share one flag)
		}
		g->since = 0;
	}
	if (!d->in_frame) {
		g->run = 0;
	}
	if (d->in_frame && g->run >= 2u) {
		out |= PKT_GFSK_SINK_BUSY;
	}
	return out;
}

void pkt_gfsk_rx_init_g3ruh(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx)
{
	(void)pkt_gfsk_rx_init_baud(r, PKT_G3RUH_BAUD, frame, ctx);
	pkt_g3ruh_rx_init(pkt_gfsk_g3ruh(r), frame, ctx);
	r->sink = pkt_g3ruh_rx_bit;
}
