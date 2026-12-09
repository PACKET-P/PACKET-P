// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// IL2P from a bit stream (pkt_il2p_rx.h)
#include "pkt_il2p_rx.h"

#include <string.h>

#include "pkt_cap.h"

enum { HUNT, READ };

// pkt_cap.c where it is built (a radio's bench build); weak: the host tests run without it
void pkt_cap_event(uint8_t why) __attribute__((weak));

static void cap_event(uint8_t why)
{
	if (pkt_cap_event != NULL) {
		pkt_cap_event(why);	// a bench capture of the live input up to here (pkt_cap.c)
	}
}

void pkt_il2p_rx_init(pkt_il2p_rx_t *r, bool crc, pkt_frame_cb frame, void *ctx)
{
	memset(r, 0, sizeof(*r));
	r->crc = crc;
	r->frame = frame;
	r->ctx = ctx;
	pkt_il2p_rx_sync(r, IL2P_SYNC_WORD, 24u, 0xFFu, 1u);
}

void pkt_il2p_rx_sync(pkt_il2p_rx_t *r, uint32_t sync, unsigned bits, uint8_t inv_xor, unsigned max_err)
{
	uint32_t mask = bits >= 32u ? 0xFFFFFFFFu : ((1u << bits) - 1u);
	uint32_t x = inv_xor * 0x01010101u;
	r->sync = sync & mask;
	r->sync_mask = mask;
	r->sync_inv = (sync ^ x) & mask;
	r->inv_xor = inv_xor;
	r->max_err = (uint8_t)max_err;
}

void pkt_il2p_rx_reset(pkt_il2p_rx_t *r)
{
	r->state = HUNT;
	r->sr = 0;
}

static void got_byte(pkt_il2p_rx_t *r, uint8_t b)
{
	r->buf[r->n++] = b;
	if (r->n == IL2P_HDR_ENC) {
		int rest = il2p_header(r->buf, r->crc, &r->hdr);
		if (rest < 0 || (size_t)rest + IL2P_HDR_ENC > sizeof(r->buf)) {
			r->bad_headers++;
			cap_event(PKT_CAP_WHY_BAD_HEADER);
			r->state = HUNT;	// the sync was noise or the header is lost; hunt again from here
			return;
		}
		r->syncs++;
		r->need = (uint16_t)(IL2P_HDR_ENC + (unsigned)rest);
	}
	if (r->n > IL2P_HDR_ENC && r->n == r->need) {
		static uint8_t ax25[IL2P_AX25_MAX];	// not on the caller's stack (see pkt_air.c rx_frame); one frame at a time
		int fixed = 0;
		int k = il2p_frame(&r->hdr, r->buf + IL2P_HDR_ENC, r->crc, ax25, sizeof(ax25), &fixed);
		r->state = HUNT;
		r->sr = 0;	// the frame's own bits must not make the next sync
		if (k < 0 || (size_t)k > PKT_AX25_MAX) {
			r->bad_frames++;
			cap_event(PKT_CAP_WHY_BAD_FRAME);
			return;
		}
		r->frames++;
		r->fixed += (uint32_t)fixed + r->hdr.fixed;
		cap_event(PKT_CAP_WHY_GOOD);
		if (r->frame != NULL) {
			r->frame(ax25, (size_t)k, r->ctx);
		}
	}
}

// At most max bits set in x: cleared one at a time, giving up past max (the hunter's cost on every bit: a CPU without
// a population count instruction calls a library routine for __builtin_popcount)
static inline bool few_bits(uint32_t x, unsigned max)
{
	for (unsigned n = 0; x != 0u; n++) {
		if (n == max) {
			return false;
		}
		x &= x - 1u;
	}
	return true;
}

void pkt_il2p_rx_bit(pkt_il2p_rx_t *r, unsigned bit)
{
	bit &= 1u;
	if (r->state == HUNT) {
		r->sr = (r->sr << 1) | bit;
		uint32_t w = r->sr & r->sync_mask;
		bool up = few_bits(w ^ r->sync, r->max_err);
		if (up || few_bits(w ^ r->sync_inv, r->max_err)) {
			r->inv = up ? 0u : r->inv_xor;
			r->state = READ;
			r->n = 0;
			r->need = IL2P_HDR_ENC;
			r->cur = 0;
			r->nbits = 0;
		}
		return;
	}
	r->cur = (uint8_t)((r->cur << 1) | bit);
	if (++r->nbits == 8u) {
		uint8_t b = r->cur ^ r->inv;
		r->nbits = 0;
		r->cur = 0;
		got_byte(r, b);
	}
}

size_t pkt_il2p_burst(const uint8_t *const *frames, const size_t *lens, unsigned nframes, uint8_t preamble,
		      unsigned pre_bytes, unsigned gap, uint8_t *out, size_t max)
{
	size_t at = 0;
	if (pre_bytes > max) {
		return 0;
	}
	memset(out, preamble, pre_bytes);
	at = pre_bytes;
	for (unsigned f = 0; f < nframes; f++) {
		if (lens[f] > PKT_AX25_MAX || at + 3u > max) {
			return 0;
		}
		out[at++] = (uint8_t)(IL2P_SYNC_WORD >> 16);
		out[at++] = (uint8_t)(IL2P_SYNC_WORD >> 8);
		out[at++] = (uint8_t)IL2P_SYNC_WORD;
		size_t e = il2p_encode(frames[f], lens[f], true, true, out + at, max - at);
		if (e == 0 || at + e + gap > max) {
			return 0;
		}
		at += e;
		memset(out + at, preamble, gap);
		at += gap;
	}
	return at;
}
