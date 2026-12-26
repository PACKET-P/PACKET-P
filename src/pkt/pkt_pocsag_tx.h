// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A POCSAG page as symbols for the software modulator (hal_afsk_t.c4_start): for testing the receiver between two radios.
// Only CONFIG_POCSAG_TX test builds and the host tests have it; the images we release don't transmit pages.
#ifndef PKT_POCSAG_TX_H
#define PKT_POCSAG_TX_H

#include <stddef.h>
#include <stdint.h>

#define PKT_POCSAG_TX_SYM_RATE	4800u	// 1200 baud: four equal symbols a bit
#define PKT_POCSAG_TX_DEV_HZ	4500u	// the outer symbols
#define PKT_POCSAG_PREAMBLE	576u	// bits
#define PKT_POCSAG_TX_BITS	(PKT_POCSAG_PREAMBLE + 6u * 544u)	// six batches

// The page's bits, first in the top bit of bits[0]: preamble, then as many batches as it needs. kind PKT_POCSAG_ALPHA,
// _NUMERIC (0-9 * U space - ) ( only) or _TONE (text ignored). The number of bits, 0 when it doesn't fit max bytes or
// can't be sent
size_t pkt_pocsag_tx_bits(uint32_t ric, uint8_t func, uint8_t kind, const char *text, uint8_t *bits, size_t max);
// Those bits as outer symbols at 4800 a second, four to a byte (01 the higher frequency, a 0; 11 the lower, a 1). Up to
// 65535; 0 when they don't fit
size_t pkt_pocsag_tx_syms(const uint8_t *bits, size_t nbits, uint16_t baud, uint8_t *syms, size_t max);

#endif
