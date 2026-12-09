// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// 9600 GFSK AX.25, "G3RUH" (NinoTNC mode 0, pdn-soundmodem's fsk9600, Dire Wolf's 9600): mode 2's modulation (9600
// baud, BT 0.5, +-3 kHz: the FM-keyed soft modulator out, the 24 kHz copy and pkt_gfsk in) with classic framing:
//
//   AX.25 HDLC (flags 0x7E, bit stuffing, the CRC-16 FCS, bits LSB first) -> NRZI (a 0 changes the level) -> the
//   self-synchronising scrambler x^17 + x^12 + 1 (out = in ^ out[-12] ^ out[-17]) -> 1 = positive deviation.
//
// Receive undoes it in the other order: descramble (out = in ^ in[-12] ^ in[-17]: right after 17 bits, whatever the
// sender's state), NRZI, HDLC. Both NRZI and the scrambler pass an inverted channel through (an inverted bit stream
// descrambles to the inverted NRZI levels, whose changes are the same), so there is no polarity to find.
//
// The HDLC halves are RadioFoundry's (core/aprs/hdlc.c, the AFSK path's): the encoder's NRZI tone bits are what gets
// scrambled, and the decoder takes the descrambled levels.
#ifndef PKT_G3RUH_H
#define PKT_G3RUH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../aprs/hdlc.h"
#include "pkt_gfsk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_G3RUH_BAUD		PKT_GFSK9600_BAUD
#define PKT_G3RUH_RATE		PKT_GFSK9600_RATE	// the receive copy: 24 kHz, as mode 2
#define PKT_G3RUH_MIN_FLAGS	8u	// the shortest flag preamble (the far descrambler needs 17 bits, its DPLL a few more)
#define PKT_G3RUH_GAP_FLAGS	2u	// flags after each frame (the closing one and one more, as pdn-soundmodem)
#define PKT_G3RUH_TAIL_FLAGS	4u	// after the last: the pulse filter's tail and the far receiver's delay

// The scrambler, one bit: *s holds the bits sent (scramble) or received (descramble), newest in bit 0
static inline unsigned pkt_g3ruh_scramble(uint32_t *s, unsigned in)
{
	unsigned out = (in ^ (*s >> 16) ^ (*s >> 11)) & 1u;
	*s = (*s << 1) | out;
	return out;
}

static inline unsigned pkt_g3ruh_descramble(uint32_t *s, unsigned in)
{
	in &= 1u;
	unsigned out = (in ^ (*s >> 16) ^ (*s >> 11)) & 1u;
	*s = (*s << 1) | in;
	return out;
}

// Transmit: one burst as channel symbols for the FM-keyed modulator (hal_afsk_t.c4_start at 9600 symbols/s, BT 0.5,
// pkt_air_gfsk9600's profile): preamble_ms of flags (at least PKT_G3RUH_MIN_FLAGS), each frame with its FCS and
// PKT_G3RUH_GAP_FLAGS after it, PKT_G3RUH_TAIL_FLAGS at the end; NRZI and scrambled, one bit a symbol as pkt_air.h's
// 2-level dibits (1 -> 01 +3, 0 -> 11 -3; four to a byte, first in bits 7-6). Returns the symbol count, 0 when a
// frame is too long or the burst doesn't fit in bytes_max
size_t pkt_g3ruh_tx_build(const uint8_t *const *frames, const size_t *lens, unsigned nframes, uint16_t preamble_ms,
			  uint8_t *syms, size_t bytes_max);

// Receive: the bit sink behind pkt_gfsk's slicer
typedef struct {
	pkt_frame_cb frame;
	void *ctx;
	uint32_t sr;		// the descrambler's received bits
	uint16_t since;		// bits since the last flag (saturates)
	uint8_t run;		// flags back to back before the frame being read (2 or more: a real preamble)
	hdlc_dec_t d;
	// Counters
	uint32_t syncs;		// flag runs heard (a preamble or a burst's flags between frames)
	uint32_t frames;	// frames whose FCS checked
	uint32_t bad_frames;	// frames after a flag run that failed the FCS or broke off (seven 1s)
} pkt_g3ruh_rx_t;

void pkt_g3ruh_rx_init(pkt_g3ruh_rx_t *g, pkt_frame_cb frame, void *ctx);
// One bit as sliced (1 = above the middle): PKT_GFSK_SINK_* flags back
unsigned pkt_g3ruh_rx_bit(void *g, unsigned bit);

// pkt_gfsk's 9600 receiver (PKT_G3RUH_RATE in) with this framing in place of IL2P: the state lives in the
// receiver's own IL2P space (pkt_gfsk_rx_t.sink_mem), so it costs no RAM beside a pkt_gfsk_rx_t
void pkt_gfsk_rx_init_g3ruh(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx);
static inline pkt_g3ruh_rx_t *pkt_gfsk_g3ruh(pkt_gfsk_rx_t *r)
{
	return (pkt_g3ruh_rx_t *)(void *)r->sink_mem;
}

#ifdef __cplusplus
}
#endif

#endif
