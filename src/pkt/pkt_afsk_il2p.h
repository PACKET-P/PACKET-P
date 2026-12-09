// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// AFSK 1200 IL2P+CRC (NinoTNC mode 7) on RadioFoundry's Bell 202 modem (core/aprs/afsk.[ch]): no NRZI, no bit
// stuffing, 1 = mark, an alternating preamble, the sync word and IL2P bytes MSB first.
//
// Transmit: the burst as RadioFoundry's tone bits (hdlc.h: LSB first in each byte, 1 = mark) for its AFSK path.
// Receive: one IL2P hunter per demodulator path (afsk_demod_t.bit_fn, patch 0001), a frame both paths read is
// delivered once.
#ifndef PKT_AFSK_IL2P_H
#define PKT_AFSK_IL2P_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_il2p_rx.h"

#define PKT_AFSK_IL2P_PATHS	2

// Tone bits for a burst: preamble_ms of alternating bits, each frame's sync and IL2P+CRC, a short tail. Returns the
// number of tone bits, 0 when it doesn't fit tones_bytes
uint32_t pkt_afsk_il2p_tones(const uint8_t *const *frames, const size_t *lens, unsigned nframes, uint16_t preamble_ms,
			     uint8_t *tones, size_t tones_bytes);

typedef struct {
	pkt_il2p_rx_t path[PKT_AFSK_IL2P_PATHS];
	pkt_frame_cb frame;
	void *ctx;
	uint16_t last_fcs;
	size_t last_len;
	uint32_t bits;		// bits seen on path 0, to age the duplicate check
	uint32_t last_at;
	uint32_t frames, dups;
	bool *hold;		// the demodulator's bit_hold
} pkt_afsk_il2p_rx_t;

// hold: the demodulator's bit_hold (or NULL)
void pkt_afsk_il2p_rx_init(pkt_afsk_il2p_rx_t *r, pkt_frame_cb frame, void *ctx, bool *hold);
// The demodulator's bit_fn (ctx = r)
void pkt_afsk_il2p_bit(unsigned path, bool mark, void *ctx);

#endif
