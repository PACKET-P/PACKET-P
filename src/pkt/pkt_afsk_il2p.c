// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// AFSK 1200 IL2P on RadioFoundry's Bell 202 modem (pkt_afsk_il2p.h)
#include "pkt_afsk_il2p.h"

#include <string.h>

#define PREAMBLE	0x55u
#define TAIL_BYTES	2u
#define DUP_BITS	600u	// half a second at 1200 Bd: the other path's copy of the same frame arrives within this

uint32_t pkt_afsk_il2p_tones(const uint8_t *const *frames, const size_t *lens, unsigned nframes, uint16_t preamble_ms,
			     uint8_t *tones, size_t tones_bytes)
{
	unsigned pre = (unsigned)preamble_ms * 1200u / 8000u;
	pre = pre < 4u ? 4u : pre;
	size_t n = pkt_il2p_burst(frames, lens, nframes, PREAMBLE, pre, TAIL_BYTES, tones, tones_bytes);
	for (size_t i = 0; i < n; i++) {	// MSB first on air -> LSB first tone bits: reverse each byte
		uint8_t b = tones[i], r = 0;
		for (unsigned k = 0; k < 8u; k++) {
			r = (uint8_t)((r << 1) | ((b >> k) & 1u));
		}
		tones[i] = r;
	}
	return (uint32_t)n * 8u;
}

static void on_frame(const uint8_t *ax25, size_t n, void *ctx)
{
	pkt_afsk_il2p_rx_t *r = ctx;
	uint16_t f = il2p_fcs(ax25, n);
	if (f == r->last_fcs && n == r->last_len && r->bits - r->last_at < DUP_BITS) {
		r->dups++;
		return;
	}
	r->last_fcs = f;
	r->last_len = n;
	r->last_at = r->bits;
	r->frames++;
	if (r->frame != NULL) {
		r->frame(ax25, n, r->ctx);
	}
}

void pkt_afsk_il2p_rx_init(pkt_afsk_il2p_rx_t *r, pkt_frame_cb frame, void *ctx, bool *hold)
{
	memset(r, 0, sizeof(*r));
	r->frame = frame;
	r->ctx = ctx;
	r->hold = hold;
	r->last_at = (uint32_t)-DUP_BITS;
	for (unsigned p = 0; p < PKT_AFSK_IL2P_PATHS; p++) {
		pkt_il2p_rx_init(&r->path[p], true, on_frame, r);
	}
}

void pkt_afsk_il2p_bit(unsigned path, bool mark, void *ctx)
{
	pkt_afsk_il2p_rx_t *r = ctx;
	if (path >= PKT_AFSK_IL2P_PATHS) {
		return;
	}
	if (path == 0) {
		r->bits++;
	}
	pkt_il2p_rx_bit(&r->path[path], mark ? 1u : 0u);
	if (r->hold != NULL) {
		bool busy = false;
		for (unsigned p = 0; p < PKT_AFSK_IL2P_PATHS; p++) {
			busy |= pkt_il2p_rx_busy(&r->path[p]);
		}
		*r->hold = busy;
	}
}
