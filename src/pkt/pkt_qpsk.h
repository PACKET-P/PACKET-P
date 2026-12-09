// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// QPSK 3600 (NinoTNC mode 5: IL2P+CRC, differential QPSK, 1800 symbols/s on a 1650 Hz audio carrier, a voice
// channel mode) on the FM audio path at 8 kHz, fixed point.
//
// Phase map (IL2P draft, pymodem, pdn-soundmodem): dibit 11 -> 0, 10 -> +90, 01 -> +270, 00 -> +180 degrees, the
// first bit on air the left one. Preamble: zero bits, so continuous reversals. Root raised cosine 0.3 both ends.
//
// 8000 / 1800 = 40/9 samples a symbol: sample n sits at n * 9/40 symbols, so with a 40-point-a-symbol pulse table
// every sample of the transmitter and every matched filter output the receiver asks for lands exactly on the grid
// (QtSoundModem decodes on 40 samples a symbol; pdn-soundmodem found the fractional ratio costs a decoder its timing
// resolution). The receiver mixes to baseband, evaluates the matched filter only at the two instants a symbol
// Gardner timing needs, and decides each symbol by its phase change from the one before.
#ifndef PKT_QPSK_H
#define PKT_QPSK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pkt_il2p_rx.h"

#define PKT_QPSK_BAUD		1800u
#define PKT_QPSK_RATE		8000u
#define PKT_QPSK_CARRIER	1650u	// fixed: the tables step it exactly
#define PKT_QPSK_PREAMBLE	0x00u

typedef struct {
	const uint8_t *bytes;
	uint32_t nsyms;
	uint32_t n, total;
	int16_t amp;		// peak counts
	uint8_t ring[8];	// cumulative quarter turns of the symbols the pulse spans (7), by symbol & 7
	uint32_t next;		// the next symbol whose phase is worked out
	uint8_t ph;		// ... and the phase before it
} pkt_qpsk_tx_t;

void pkt_qpsk_tx_start(pkt_qpsk_tx_t *t, const uint8_t *bytes, size_t nbytes, int16_t amp);
size_t pkt_qpsk_tx_pcm(pkt_qpsk_tx_t *t, int16_t *out, size_t max);

#define PKT_QPSK_RING	64

// Receiver (docs/QPSK-RECEIVER.md: the design and the bench's numbers for each choice). Build switches, the
// defaults measured best: equalizer taps at T/2 (1: none) and its centre tap (even); the LMS step, 2^-MU for the
// first EQ_FAST symbols of a burst and 2^-MU2 after; the passes and starts over the data's first symbols (0: none);
// how many symbols later the kept decision is made; the reversal run that stops the LMS; coherent decisions (else the
// equalized differential product); the DCD's levels (x 256) and a deframer reset when it falls; the timing loop's
// gains with a signal in hand; the carrier: the smallest preamble frequency taken (Q12 radians over four symbols),
// the data's phase loop
#ifndef PKT_QPSK_EQ_TAPS
#define PKT_QPSK_EQ_TAPS	5
#endif
#ifndef PKT_QPSK_EQ_CENTER
#define PKT_QPSK_EQ_CENTER	2
#endif
#ifndef PKT_QPSK_EQ_MU
#define PKT_QPSK_EQ_MU		4
#endif
#ifndef PKT_QPSK_EQ_MU2
#define PKT_QPSK_EQ_MU2		7
#endif
#ifndef PKT_QPSK_EQ_FAST
#define PKT_QPSK_EQ_FAST	64
#endif
#ifndef PKT_QPSK_EQ_PASSES
#define PKT_QPSK_EQ_PASSES	3
#endif
#ifndef PKT_QPSK_EQ_STARTS
#define PKT_QPSK_EQ_STARTS	3	// 1 or 3
#endif
#ifndef PKT_QPSK_WARM
#define PKT_QPSK_WARM		24	// reversals with the carrier up that set the taps up again for the next frame (0: never)
#endif
#ifndef PKT_QPSK_LAG
#define PKT_QPSK_LAG		28
#endif
#ifndef PKT_QPSK_REV_RUN
#define PKT_QPSK_REV_RUN	3
#endif
#ifndef PKT_QPSK_COHERENT
#define PKT_QPSK_COHERENT	1
#endif
#ifndef PKT_QPSK_DCD_ON
#define PKT_QPSK_DCD_ON		128
#endif
#ifndef PKT_QPSK_DCD_OFF
#define PKT_QPSK_DCD_OFF	0
#endif
#ifndef PKT_QPSK_DCD_RESET
#define PKT_QPSK_DCD_RESET	1
#endif
#ifndef PKT_QPSK_LOCK_KP
#define PKT_QPSK_LOCK_KP	256
#endif
#ifndef PKT_QPSK_LOCK_KI
#define PKT_QPSK_LOCK_KI	(1 << 18)
#endif
#ifndef PKT_QPSK_FDEAD
#define PKT_QPSK_FDEAD		58	// 2 Hz (x 4 when the turns scatter)
#endif
#ifndef PKT_QPSK_PLL_KP
#define PKT_QPSK_PLL_KP		6700	// x angle (Q11): 1/50 of it a symbol
#endif
#ifndef PKT_QPSK_PLL_KI
#define PKT_QPSK_PLL_KI		67	// 1/5000
#endif
#define PKT_QPSK_FR_MAX		(1 << 27)	// 1/32 cycle a symbol: 56 Hz
// The T/2 history: a power of two over the lag's and the taps' span
#define PKT_QPSK_HIST	(2 * PKT_QPSK_LAG + PKT_QPSK_EQ_TAPS + 2 <= 16 ? 16 : 2 * PKT_QPSK_LAG + PKT_QPSK_EQ_TAPS + 2 <= 32 ? 32 : \
			 2 * PKT_QPSK_LAG + PKT_QPSK_EQ_TAPS + 2 <= 64 ? 64 : 128)

typedef struct {
	int16_t ri[PKT_QPSK_RING], rq[PKT_QPSK_RING];	// baseband, indexed by sample number
	uint32_t n;		// samples in
	int64_t t;		// the next symbol instant, 1/40 symbol units (sample k sits at 9k)
	int32_t pi, pq;		// the last symbol's matched filter output
	int32_t pwr;		// average symbol power, for the timing error's scale
	int32_t terr;		// timing loop integrator
	uint32_t syms;
	int32_t gain;		// matched filter to the equalizer's level, Q16
	uint32_t th;		// carrier phase taken out, 2^32 a cycle
	int32_t fr;		// ... and the frequency loop's turn a symbol
	int16_t xr[PKT_QPSK_HIST], xi[PKT_QPSK_HIST];	// the equalizer's input, T/2 apart
	int32_t wr[PKT_QPSK_EQ_TAPS], wi[PKT_QPSK_EQ_TAPS];	// taps, Q20
	int32_t yr1, yi1;	// the last tentative symbol
	int32_t dr1, di1;	// the last kept one
	int32_t dcd_c;		// decision coherence, x 256
	int32_t c4, s4;		// the burst's first data symbols to the fourth power, summed (x 256)
	int32_t fc, fs;		// the preamble's turns (less half a cycle), summed
	uint8_t qrun;		// symbols in the current run of reversals (from the third)
	uint16_t fn;		// ... and turns summed in fc, fs
	uint8_t hp;		// the history's newest
	uint8_t qd;		// the last kept quadrant
	uint8_t rev;		// tentative reversals in a row
	uint16_t adapted;	// LMS steps since the DCD rose
	uint16_t syncs0;	// the deframer's syncs when the taps were last set up
	uint8_t drop;		// symbols until the deframer is reset (the DCD fell), 0: none due
	bool dcd;
	bool warm;		// the taps up to now are a start when the next frame's data begins
	pkt_il2p_rx_t il2p;
} pkt_qpsk_rx_t;

void pkt_qpsk_rx_init(pkt_qpsk_rx_t *r, pkt_frame_cb frame, void *ctx);
void pkt_qpsk_rx(pkt_qpsk_rx_t *r, const int16_t *s, size_t n);

#endif
