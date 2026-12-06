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

typedef struct {
	int16_t ri[PKT_QPSK_RING], rq[PKT_QPSK_RING];	// baseband, indexed by sample number
	uint32_t n;		// samples in
	int64_t t;		// the next symbol instant, 1/40 symbol units (sample k sits at 9k)
	int32_t pi, pq;		// the last symbol's matched filter output
	int32_t pwr;		// average symbol power, for the timing error's scale
	int32_t terr;		// timing loop integrator
	uint32_t syms;
	pkt_il2p_rx_t il2p;
} pkt_qpsk_rx_t;

void pkt_qpsk_rx_init(pkt_qpsk_rx_t *r, pkt_frame_cb frame, void *ctx);
void pkt_qpsk_rx(pkt_qpsk_rx_t *r, const int16_t *s, size_t n);

#endif
