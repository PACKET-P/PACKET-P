// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// POCSAG (ITU-R M.584, radiopaging code no. 1): the pager's receiver, 512, 1200 or 2400 baud. Discriminator samples at
// 8 kHz in (the board's receive tap, hal_baseband.h), decoded pages out through a callback. Portable, no RadioFoundry;
// host tested against pkt_pocsag_tx.c (tests/test_pocsag.c).
//
// On air: 2-level FSK, +-4.5 kHz, a 1 the lower frequency. At least 576 bits of 1010..., then batches of a 32-bit sync
// word and 8 frames of two 32-bit codewords (BCH(31,21) and even parity). A pager's address (RIC, 21 bits) is sent in
// the frame its low 3 bits name; the message's 20-bit words follow it, into the next batches when long.
//
// The receiver takes either polarity. A transmission's first sync word needs preamble shortly before it, or no bit
// errors, so that noise doesn't start one.
#ifndef PKT_POCSAG_H
#define PKT_POCSAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PKT_POCSAG_RATE		8000u	// samples a second
#define PKT_POCSAG_RIC_MAX	0x1FFFFFu
#define PKT_POCSAG_TEXT_MAX	200u	// characters kept of a page
#define PKT_POCSAG_SYNC		0x7CD215D8u
#define PKT_POCSAG_IDLE		0x7A89C197u

enum { PKT_POCSAG_ALPHA, PKT_POCSAG_NUMERIC, PKT_POCSAG_TONE };

typedef struct {
	uint32_t ric;
	uint8_t func;		// 0-3 (A-D)
	uint8_t kind;		// PKT_POCSAG_*: numeric for function 0, tone when it has no message words, else text
	uint8_t lost;		// message words past correcting (saturates); their characters read '?'
	uint8_t fixed;		// bits corrected (saturates)
	bool cut;		// longer than PKT_POCSAG_TEXT_MAX
	uint8_t len;
	char text[PKT_POCSAG_TEXT_MAX + 1u];
} pkt_pocsag_page_t;

typedef struct {
	uint32_t preambles;	// preambles seen
	uint32_t syncs;		// batches
	uint32_t words;		// codewords
	uint32_t fixed;		// bits corrected
	uint32_t bad;		// codewords past correcting
	uint32_t pages;
} pkt_pocsag_stats_t;

typedef struct {
	void (*page)(void *ctx, const pkt_pocsag_page_t *p);
	void *ctx;
	pkt_pocsag_stats_t stats;
	// The bit clock and slicer
	uint32_t step, phase;	// 2^32 a bit: the levels change at 0, a bit is read at half
	int16_t box[16];	// the last bit's samples (the matched filter)
	uint8_t box_n, box_at;
	int32_t sum, last;	// their sum now and a sample ago
	int32_t mean;		// out of a batch: the signal's middle, 1/64ths
	int32_t hi, lo;		// in a batch: the two levels, 1/64ths
	int32_t thr;		// what the slicer cuts at
	int32_t soft[32];	// the sums the last 32 bits were read from
	uint8_t soft_at;
	// Bits to codewords
	uint32_t sr;		// the last 32 bits as sliced
	uint16_t pre_bits;	// how much longer a sync word may follow the preamble
	bool in_pre;
	bool in_batch, inverted;
	uint8_t bits, at;	// bits of the codeword in hand, its place in the batch (16: the next sync word)
	uint32_t word;
	// The page in hand
	bool in_page;
	uint8_t bad_run;
	uint8_t acc, acc_n;	// a character's bits so far
	bool acc_bad, ended;
	pkt_pocsag_page_t pg;
} pkt_pocsag_rx_t;

bool pkt_pocsag_baud_ok(uint16_t baud);		// 512, 1200, 2400
// False (and nothing received) for another baud
bool pkt_pocsag_rx_init(pkt_pocsag_rx_t *r, uint16_t baud, void (*page)(void *ctx, const pkt_pocsag_page_t *p), void *ctx);
void pkt_pocsag_rx(pkt_pocsag_rx_t *r, const int16_t *s, size_t n);
// One sliced bit (pkt_pocsag_rx does this; the tests too)
void pkt_pocsag_rx_bit(pkt_pocsag_rx_t *r, unsigned bit);
// The receiver leaves the frequency: a page in hand is given as far as it got, and the next one needs a new sync word
void pkt_pocsag_rx_end(pkt_pocsag_rx_t *r);
// A POCSAG transmission is there: a preamble just now, or a batch being received (Scan stays for it)
static inline bool pkt_pocsag_rx_busy(const pkt_pocsag_rx_t *r) { return r->in_batch || r->pre_bits != 0; }
// Corrects a codeword in place: the bits fixed, 0-2, or -1 past correcting
int pkt_pocsag_correct(uint32_t *w);
// A codeword from its 21 information bits (the top ones of info)
uint32_t pkt_pocsag_codeword(uint32_t info);

#endif
