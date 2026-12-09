// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The NinoTNC baseband packet modes on RadioFoundry's air interface (hal_air.h, core/air): IL2P+CRC frames as
// symbols, through the framer to whichever provider the board has (on the DM-32UV: the HR_C7000 transmitting, the
// soft modem receiving on the discriminator copy).
//
//   9600 C4FSK (NinoTNC mode 3): 4800 symbols/s, 4 levels, the DMR dibit map (01 +3, 00 +1,
//     10 -1, 11 -3: hal_air.h's own), Gaussian BT 0.6, 2.5 kHz outer deviation. Preamble 0x77 (+3 -3 ...), then
//     the 16 outer symbols 5D 57 DF 7F in place of IL2P's 24-bit sync word, then the IL2P bytes, four symbols each
//   4800 GFSK (NinoTNC mode 4): 4800 symbols/s, 2 levels, 1 = positive deviation (+3), 1.2 kHz (MSK, h = 0.5),
//     Gaussian BT 0.5. Alternating preamble, the sync word F15E48, the IL2P bytes MSB first; no NRZI, no G3RUH
//     scrambler (IL2P scrambles its own blocks)
//   19200 C4FSK (NinoTNC mode 1): mode 3's framing at 9600 symbols/s, 5 kHz outer deviation at NinoTNC (this radio's
//     modulator reaches about 3.3 kHz). The DM-32 receives it on a 32 kHz copy through its own soft modem and framer
//   9600 GFSK (NinoTNC mode 2): the same framing at 9600 symbols/s, 3 kHz deviation (the MMDVM_HS hat's and G3RUH's).
//     Transmit only here: the DM-32 receives it with pkt_gfsk on a 24 kHz copy, not through a session
//
// Receive takes either polarity (an FM chain may invert): each mode lists its sync pattern both ways round.
#ifndef PKT_AIR_H
#define PKT_AIR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../air/air_framer.h"
#include "il2p.h"

#include "pkt_limits.h"	// PKT_AX25_MAX, PKT_IL2P_ENC_MAX

#define PKT_C4FSK_SYNC_SYMS	16u
#define PKT_GFSK_SYNC_SYMS	24u
#define PKT_AIR_BUF_SYMS	(PKT_GFSK_SYNC_SYMS + 8u * PKT_IL2P_ENC_MAX)	// the 2-level mode's longest unit

extern const air_mode_t pkt_air_c4fsk9600;
extern const air_mode_t pkt_air_gfsk4800;
extern const air_mode_t pkt_air_gfsk9600;
extern const air_mode_t pkt_air_c4fsk19200;

// The receive side: the mode's hooks' ctx (air_session_open's mode_ctx)
typedef struct {
	void (*frame)(const uint8_t *ax25, size_t n, void *ctx);	// a frame that passed RS and the CRC
	void *ctx;
	bool crc;		// IL2P+CRC (the NinoTNC modes): true
	// Working state
	il2p_hdr_t hdr;		// the unit in hand's header (head hook)
	// Counters
	uint32_t syncs;		// headers the hook took
	uint32_t bad_headers;	// syncs whose header RS could not repair (noise that looked like a sync)
	uint32_t frames;	// frames delivered
	uint32_t bad_frames;	// payload beyond repair or a CRC mismatch
	uint32_t fixed;		// RS symbols corrected in delivered frames, headers included
	uint32_t inverted;	// frames received in the inverted sense
} pkt_air_rx_t;

void pkt_air_rx_init(pkt_air_rx_t *rx, void (*frame)(const uint8_t *ax25, size_t n, void *ctx), void *ctx);

// Transmit: one burst as channel symbols (dibits, four a byte, first symbol in bits 7-6): preamble_ms of
// preamble, then each frame (sync + IL2P+CRC) with a short run of preamble between and after them (the tail
// flushes the transmit filter). Returns the number of symbols, 0 when a frame can't be encoded or syms is too
// small. bytes_max: the size of syms in bytes
size_t pkt_air_tx_build(const air_mode_t *m, const uint8_t *const *frames, const size_t *lens, unsigned nframes,
			uint16_t preamble_ms, uint8_t *syms, size_t bytes_max);

#endif
