// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// POCSAG pages for tests (pkt_pocsag_tx.h)
#include "pkt_pocsag_tx.h"

#include <string.h>

#include "pkt_pocsag.h"

typedef struct {
	uint8_t *out;
	size_t n, max;		// bits
} bits_t;

static void put(bits_t *b, uint32_t w)
{
	for (unsigned i = 0; i < 32u; i++, b->n++) {
		if (b->n < b->max && ((w >> (31u - i)) & 1u)) {
			b->out[b->n / 8u] |= (uint8_t)(0x80u >> (b->n % 8u));
		}
	}
}

// Message bit i of the text, least significant bit of each character first
static int text_bit(const char *text, size_t len, unsigned width, size_t i)
{
	static const char digits[] = "0123456789*U -)(";
	size_t c = i / width;
	unsigned v = width == 4u ? 0xCu : 0x04u;	// past the end: spaces, or an EOT
	if (c < len) {
		v = (unsigned char)text[c];
		if (width == 4u) {
			const char *p = strchr(digits, text[c]);
			if (p == NULL) {
				return -1;
			}
			v = (unsigned)(p - digits);
		} else if (v >= 0x80u) {
			return -1;
		}
	} else if (width == 7u && c > len) {
		v = 0;
	}
	return (int)((v >> (i % width)) & 1u);
}

size_t pkt_pocsag_tx_bits(uint32_t ric, uint8_t func, uint8_t kind, const char *text, uint8_t *bits, size_t max)
{
	unsigned width = kind == PKT_POCSAG_NUMERIC ? 4u : 7u;
	size_t len = kind == PKT_POCSAG_TONE ? 0 : strlen(text);
	size_t words = kind == PKT_POCSAG_TONE ? 0 : ((len + (width == 7u ? 1u : 0u)) * width + 19u) / 20u;
	if (ric > PKT_POCSAG_RIC_MAX || func > 3u) {
		return 0;
	}
	bits_t b = { bits, 0, max * 8u };
	memset(bits, 0, max);
	for (unsigned i = 0; i < PKT_POCSAG_PREAMBLE / 32u; i++) {
		put(&b, 0xAAAAAAAAu);
	}
	size_t first = (ric & 7u) * 2u, end = first + 1u + words;	// the address word, the message words, then idle
	for (size_t at = 0; at <= end || at % 16u != 0; at++) {
		if (at % 16u == 0) {
			put(&b, PKT_POCSAG_SYNC);
		}
		uint32_t w = PKT_POCSAG_IDLE;
		if (at == first) {
			w = pkt_pocsag_codeword(((ric >> 3) << 13) | ((uint32_t)func << 11));
		} else if (at > first && at < end) {
			uint32_t info = 0x80000000u;
			for (unsigned i = 0; i < 20u; i++) {
				int v = text_bit(text, len, width, (at - first - 1u) * 20u + i);
				if (v < 0) {
					return 0;
				}
				info |= (uint32_t)v << (30u - i);
			}
			w = pkt_pocsag_codeword(info);
		}
		put(&b, w);
	}
	return b.n <= b.max ? b.n : 0;
}

size_t pkt_pocsag_tx_syms(const uint8_t *bits, size_t nbits, uint16_t baud, uint8_t *syms, size_t max)
{
	size_t n = (nbits * PKT_POCSAG_TX_SYM_RATE + baud - 1u) / baud;	// 512 baud: 9 or 10 symbols a bit
	if (!pkt_pocsag_baud_ok(baud) || n > 65535u || (n + 3u) / 4u > max) {
		return 0;
	}
	memset(syms, 0, (n + 3u) / 4u);
	for (size_t i = 0; i < n; i++) {
		size_t k = i * baud / PKT_POCSAG_TX_SYM_RATE;
		unsigned one = (bits[k / 8u] >> (7u - k % 8u)) & 1u;
		syms[i / 4u] |= (uint8_t)((one ? 3u : 1u) << (6u - 2u * (i % 4u)));
	}
	return n;
}
