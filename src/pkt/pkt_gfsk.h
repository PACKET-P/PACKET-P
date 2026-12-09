// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// GFSK 4800 (NinoTNC mode 4: IL2P+CRC, 1 = positive deviation, BT 0.5, MSK deviation) as 8 kHz audio: PCM out to a
// modulator, discriminator samples in. The receiver also takes GFSK 9600 (NinoTNC mode 2, framed as mode 4) from a
// 24 kHz copy (pkt_gfsk_rx_init_baud), and C4FSK 19200 (pkt_gfsk_rx_init_c4). Fixed point throughout. On the DM-32
// only the receiver is used, on the flat discriminator copy (the receive tap); it transmits on the 4FSK PHY
// (pkt_air.h) or the FM-keyed modulator, the FM audio path being a voice path (docs/GFSK-ON-THE-RADIO.md).
//
// Transmit sums the Gaussian frequency pulse at each sample's exact place (8000/4800 = 5/3 samples a symbol, so the
// pulse table has 320 points a symbol and every sample lands on one). Receive (docs/FSK-RX-CPU.md) evaluates the
// low-pass that shapes it only at the instants it needs, from a table of the filter at 8 instants between two input
// samples: each symbol's instant, and the instant half a symbol before it where the symbol moved, for Gardner's timing
// detector (pkt_qpsk's design). It slices against a tracked envelope midpoint (four tracked levels and an equalizer at
// C4FSK 19200) and hands bits to the IL2P hunter (either polarity), or at 9600 to G3RUH's descrambler and HDLC
// (pkt_g3ruh.h: NinoTNC mode 0, the same modulation as mode 2).
#ifndef PKT_GFSK_H
#define PKT_GFSK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_il2p_rx.h"

#define PKT_GFSK_BAUD		4800u
#define PKT_GFSK_RATE		8000u
#define PKT_GFSK_PREAMBLE	0x55u	// alternating bits
#define PKT_GFSK9600_BAUD	9600u
#define PKT_GFSK9600_RATE	24000u	// the receiver's input rate at 9600
#define PKT_C4FSK19200_RATE	24000u	// ... and for C4FSK 19200 (9600 symbols/s, 4 levels)
#define PKT_C4FSK_SYNC_WORD	0x5D57DF7Fu	// C4FSK's 16 sync symbols as dibits (pkt_air.h)

typedef struct {
	const uint8_t *bytes;	// the burst (pkt_il2p_burst), sent MSB first
	uint32_t nbits;
	uint32_t n;		// the next output sample
	uint32_t total;		// samples in the burst
	int16_t amp;		// counts of a run of ones (full deviation)
} pkt_gfsk_tx_t;

void pkt_gfsk_tx_start(pkt_gfsk_tx_t *t, const uint8_t *bytes, size_t nbytes, int16_t amp);
// Up to max samples; 0 when the burst is out
size_t pkt_gfsk_tx_pcm(pkt_gfsk_tx_t *t, int16_t *out, size_t max);

// The receive low-pass's instants a sample (pkt_tables.h's LPF_PH): the timing's resolution, 1/20 symbol at 9600 from
// 24 kHz, 1/13 at 4800 from 8 kHz (16 decoded no better in simulation, docs/FSK-RX-CPU.md)
#define PKT_GFSK_PH		8
// The 4-level symbol equalizer's taps (odd, 3 or more)
#ifndef PKT_GFSK_EQ_TAPS
#define PKT_GFSK_EQ_TAPS	5
#endif

typedef struct {
	int16_t x[32];		// input history, each sample twice (at xi and xi + 16): the newest at x[xi + 16], the
				// taps' window always one run behind it
	uint8_t xi;
	uint8_t taps;		// low-pass taps an instant (12 at 24 kHz, 8 at 8 kHz)
	uint8_t levels;		// 2, or 4 (C4FSK 19200: dibits out, 01 +3, 00 +1, 10 -1, 11 -3)
	uint8_t eq_mu;		// 4 levels: the equalizer's LMS step in a frame (2^-mu); 0: fixed taps
	int16_t lpf[PKT_GFSK_PH * 12];	// the low-pass at PKT_GFSK_PH instants a sample, Q15, instant p's taps at p x taps,
				// the oldest sample's first (copied from the table: a radio without a data cache reads flash slowly)
	int32_t t;		// the next symbol instant, input samples (Q16) after the newest sample
	int32_t sps;		// a symbol in input samples (Q16)
	int32_t kh, kl;		// the timing loop's gains hunting and in a frame (Q8 of a timing error to Q16 samples)
	int32_t hi, lo;		// envelope trackers, input counts x 256
	int32_t lv[4];		// 4 levels: +3, +1, -1, -3 as decided (input counts x 256); lv[0] == lv[3]: not set yet
	int16_t hs[32];		// 4 levels: the last symbol samples (input counts), the newest at hi_at; the equalizer
				// decides PKT_GFSK_EQ_TAPS / 2 symbols late, and is taught on a sync's 16 symbols
	uint8_t hi_at;
	int32_t ew[PKT_GFSK_EQ_TAPS];	// ... and its taps, Q14 (the centre one unused: one)
	int32_t ew0;		// ... the next-door taps' start
	int32_t yp;		// the last symbol instant's filtered sample (input counts x 256)
	int32_t ia;		// 2^20 / the signal's amplitude (input counts), for the timing error's scale
	int32_t ac;		// ... the amplitude (input counts, 32 to 32767)
	uint32_t bits;
	uint32_t pre_sh;	// the last 32 bits, for the preamble (0x55 / 0xAA)
	uint32_t pre_hits;	// preambles recognised (channel busy: someone keyed up)
	// Another framing's bit sink in place of the IL2P hunter (G3RUH's HDLC, pkt_g3ruh.h), NULL for IL2P: each 2-level
	// bit as sliced (1 above the middle) in, PKT_GFSK_SINK_* flags out. Its state lives in sink_mem, over IL2P's
	unsigned (*sink)(void *state, unsigned bit);
	bool sink_busy;		// the sink's last PKT_GFSK_SINK_BUSY
	union {
		pkt_il2p_rx_t il2p;
		uint32_t sink_mem[(sizeof(pkt_il2p_rx_t) + 3u) / 4u];
	};
} pkt_gfsk_rx_t;

#define PKT_GFSK_SINK_BUSY	1u	// in a frame (the clock held steady; DCD)
#define PKT_GFSK_SINK_PREAMBLE	2u	// a preamble seen (pre_hits counts it)

// GFSK 4800 from 8 kHz
void pkt_gfsk_rx_init(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx);
// PKT_GFSK_BAUD from PKT_GFSK_RATE, or PKT_GFSK9600_BAUD from PKT_GFSK9600_RATE; false for another baud
bool pkt_gfsk_rx_init_baud(pkt_gfsk_rx_t *r, uint32_t baud, pkt_frame_cb frame, void *ctx);
// C4FSK 19200 (NinoTNC mode 1) from PKT_C4FSK19200_RATE: the same front end and clock recovery, sliced at four levels
// against the tracked envelope (the outer levels its peaks), the C4FSK sync to the IL2P hunter
void pkt_gfsk_rx_init_c4(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx);
// C4FSK 9600 (NinoTNC mode 3, 4800 symbols/s) the same way from PKT_GFSK_RATE: the tap receiver 9600CI could use in
// place of the air session's soft modem (docs/FSK-RX-CPU.md; the radio still uses the soft modem)
void pkt_gfsk_rx_init_c4_4800(pkt_gfsk_rx_t *r, pkt_frame_cb frame, void *ctx);
void pkt_gfsk_rx(pkt_gfsk_rx_t *r, const int16_t *s, size_t n);
// Channel busy by the decoder (a TNC's DCD): in a frame, or a preamble seen (pre_hits moved)
static inline bool pkt_gfsk_rx_in_frame(const pkt_gfsk_rx_t *r)
{
	return r->sink != NULL ? r->sink_busy : pkt_il2p_rx_busy(&r->il2p);
}

#endif
