// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// IL2P from a bit stream (the FM audio modems: GFSK, QPSK, AFSK; the MMDVM_HS hat's ADF7021 bits): hunts the sync
// in either sense with at most max_err bits wrong, reads the 15-byte header, takes the length it gives, and decodes
// the frame. Bits as they were on air, MSB of each byte first; an inverted channel is found by its inverted sync
// and read upside down. The sync is IL2P's 24-bit word unless pkt_il2p_rx_sync() sets another: C4FSK's 32 bits
// 5D 57 DF 7F as dibits (an inverted 4-level channel flips each symbol's first bit, so its mask is 0xAA a byte).
#ifndef PKT_IL2P_RX_H
#define PKT_IL2P_RX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "il2p.h"
#include "pkt_limits.h"	// PKT_AX25_MAX, PKT_IL2P_ENC_MAX

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*pkt_frame_cb)(const uint8_t *ax25, size_t n, void *ctx);

typedef struct {
	pkt_frame_cb frame;
	void *ctx;
	bool crc;		// IL2P+CRC (the NinoTNC modes): true
	uint32_t sr;		// the last 32 bits
	uint32_t sync, sync_mask, sync_inv;	// the pattern, its bits, and the pattern as an inverted channel gives it
	uint8_t inv_xor;	// what inversion does to a byte: 0xFF (2 levels) or 0xAA (4 levels, dibits)
	uint8_t max_err;	// sync bits allowed wrong
	uint8_t state;
	uint8_t inv;		// 0, or inv_xor while reading an inverted frame
	uint8_t cur, nbits;
	uint16_t n, need;	// bytes in buf, bytes the unit needs
	il2p_hdr_t hdr;
	uint8_t buf[PKT_IL2P_ENC_MAX];
	// Counters
	uint32_t syncs, bad_headers, frames, bad_frames, fixed;
} pkt_il2p_rx_t;

void pkt_il2p_rx_init(pkt_il2p_rx_t *r, bool crc, pkt_frame_cb frame, void *ctx);
// Another sync pattern (call after init): `bits` long (up to 32), inv_xor 0xFF or 0xAA (see above)
void pkt_il2p_rx_sync(pkt_il2p_rx_t *r, uint32_t sync, unsigned bits, uint8_t inv_xor, unsigned max_err);
void pkt_il2p_rx_reset(pkt_il2p_rx_t *r);	// back to hunting (carrier gone)
void pkt_il2p_rx_bit(pkt_il2p_rx_t *r, unsigned bit);
// True while a frame is being read (a sync was taken)
static inline bool pkt_il2p_rx_busy(const pkt_il2p_rx_t *r)
{
	return r->state != 0;
}

// Transmit side for the bit modems: one burst as bytes (sent MSB first): preamble bytes, then per frame the sync
// word and IL2P+CRC, with `gap` preamble bytes after each. Returns the byte count, 0 when it doesn't fit
size_t pkt_il2p_burst(const uint8_t *const *frames, const size_t *lens, unsigned nframes, uint8_t preamble,
		      unsigned pre_bytes, unsigned gap, uint8_t *out, size_t max);

#ifdef __cplusplus
}
#endif

#endif
