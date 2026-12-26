// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The POCSAG receiver (pkt_pocsag.h)
#include "pkt_pocsag.h"

#include <string.h>

#define GEN		0x769u		// x^10 + x^9 + x^8 + x^6 + x^5 + x^3 + 1
#define HALF		0x80000000u
#define PRE_ERRS	2u		// bit errors in the 32 bits that make a preamble
#define PRE_VALID	96u		// a sync word may follow this many bits after the last of it
#define SYNC_ERRS	2u		// in the first sync word, after a preamble
#define RESYNC_ERRS	4u		// in a later batch's, where it is due
#define BAD_RUN		3u		// this many bad codewords in a row end a page
#define FRAC		6		// mean, hi, lo and thr are 1/64ths

static uint32_t parity(uint32_t w) { return (uint32_t)__builtin_popcount(w) & 1u; }

// Bits 31..11 are the information, 10..1 the BCH remainder, 0 the parity
static uint32_t remainder10(uint32_t w)
{
	uint32_t r = w >> 1;
	for (int b = 30; b >= 10; b--) {
		if ((r >> b) & 1u) {
			r ^= GEN << (b - 10);
		}
	}
	return r;
}

uint32_t pkt_pocsag_codeword(uint32_t info)
{
	uint32_t w = info & 0xFFFFF800u;
	w |= remainder10(w) << 1;
	return w | parity(w);
}

// Linear: a received word's syndrome is its error pattern's. The parity goes in bit 10
static uint32_t syndrome(uint32_t w) { return remainder10(w) | (parity(w) << 10); }

int pkt_pocsag_correct(uint32_t *w)
{
	uint32_t s = syndrome(*w);
	if (s == 0) {
		return 0;
	}
	uint32_t one[32];
	for (unsigned i = 0; i < 32u; i++) {
		one[i] = syndrome(1u << i);
		if (one[i] == s) {
			*w ^= 1u << i;
			return 1;
		}
	}
	for (unsigned i = 0; (s >> 10) == 0 && i < 31u; i++) {	// two errors leave the parity even
		for (unsigned j = i + 1u; j < 32u; j++) {
			if ((one[i] ^ one[j]) == s) {
				*w ^= (1u << i) | (1u << j);
				return 2;
			}
		}
	}
	return -1;
}

// --- The page ---

static void put_char(pkt_pocsag_rx_t *r, char c)
{
	if (r->pg.len < PKT_POCSAG_TEXT_MAX) {
		r->pg.text[r->pg.len++] = c;
	} else {
		r->pg.cut = true;
	}
}

// A message word's 20 bits: characters of 7 bits (numeric: 4), the least significant sent first
static void put_word(pkt_pocsag_rx_t *r, uint32_t data, bool bad)
{
	static const char digits[] = "0123456789*U -)(";
	bool numeric = r->pg.func == 0;
	r->pg.kind = numeric ? PKT_POCSAG_NUMERIC : PKT_POCSAG_ALPHA;
	for (int b = 19; b >= 0; b--) {
		r->acc |= (uint8_t)(((data >> b) & 1u) << r->acc_n);
		r->acc_bad = r->acc_bad || bad;
		if (++r->acc_n < (numeric ? 4u : 7u)) {
			continue;
		}
		uint8_t c = r->acc;
		if (r->ended) {
			// past the text's end: padding
		} else if (r->acc_bad) {
			put_char(r, '?');
		} else if (numeric) {
			put_char(r, digits[c]);
		} else if (c == 0x03u || c == 0x04u || c == 0x17u || c == 0) {
			r->ended = true;	// ETX, EOT, ETB, or the padding
		} else {
			put_char(r, c >= 0x20u ? (char)c : ' ');	// 0x7F stays: a rubric's '~' (pkt_rubric.h)
		}
		r->acc = r->acc_n = 0;
		r->acc_bad = false;
	}
}

static void page_end(pkt_pocsag_rx_t *r)
{
	if (!r->in_page) {
		return;
	}
	r->in_page = false;
	while (r->pg.len > 0 && r->pg.text[r->pg.len - 1u] == ' ') {
		r->pg.len--;		// a numeric page is padded with spaces
	}
	r->pg.text[r->pg.len] = 0;
	r->stats.pages++;
	if (r->page != NULL) {
		r->page(r->ctx, &r->pg);
	}
}

static void codeword(pkt_pocsag_rx_t *r, uint32_t w)
{
	int f = pkt_pocsag_correct(&w);
	r->stats.words++;
	if (f < 0) {
		r->stats.bad++;
		if (r->in_page) {
			if (++r->bad_run >= BAD_RUN) {
				page_end(r);
			} else {
				r->pg.lost = (uint8_t)(r->pg.lost + (r->pg.lost < 255u));
				put_word(r, 0, true);	// its place kept, so the characters after it line up
			}
		}
		return;
	}
	r->stats.fixed += (uint32_t)f;
	r->bad_run = 0;
	if (w == PKT_POCSAG_IDLE) {
		page_end(r);
	} else if ((w & HALF) == 0) {
		page_end(r);
		memset(&r->pg, 0, sizeof(r->pg));
		r->pg.ric = ((w >> 13) << 3) | (r->at / 2u);
		r->pg.func = (uint8_t)((w >> 11) & 3u);
		r->pg.kind = PKT_POCSAG_TONE;
		r->pg.fixed = (uint8_t)f;
		r->acc = r->acc_n = 0;
		r->acc_bad = r->ended = false;
		r->in_page = true;
	} else if (r->in_page) {
		r->pg.fixed = (uint8_t)(r->pg.fixed > 253u ? 255u : r->pg.fixed + (unsigned)f);
		put_word(r, (w >> 11) & 0xFFFFFu, false);
	}
}

// --- Bits ---

static unsigned diff(uint32_t a, uint32_t b) { return (unsigned)__builtin_popcount(a ^ b); }

// A batch starts: the slicer's two levels from the sync word's own bits
static void batch_start(pkt_pocsag_rx_t *r, bool inverted)
{
	int32_t hi = 0, lo = 0;
	unsigned n = 0;
	for (unsigned i = 0; i < 32u; i++) {	// bit i of sr was read i bits ago
		int32_t v = r->soft[(r->soft_at - 1u - i) & 31u];
		if ((r->sr >> i) & 1u) {
			hi += v;
			n++;
		} else {
			lo += v;
		}
	}
	if (n != 0 && n != 32u) {
		r->hi = hi / (int32_t)n * (1 << FRAC);
		r->lo = lo / (int32_t)(32u - n) * (1 << FRAC);
		r->thr = (r->hi + r->lo) / 2;
	}
	r->in_batch = true;
	r->inverted = inverted;
	r->pre_bits = 0;
	r->in_pre = false;
	r->bits = r->at = 0;
	r->stats.syncs++;
}

static void batch_lost(pkt_pocsag_rx_t *r)
{
	page_end(r);
	r->in_batch = false;
	r->pre_bits = 0;
	r->mean = r->thr;
	r->sr = 0;
}

void pkt_pocsag_rx_bit(pkt_pocsag_rx_t *r, unsigned bit)
{
	r->sr = (r->sr << 1) | (bit & 1u);
	if (!r->in_batch) {
		bool pre = diff(r->sr, 0xAAAAAAAAu) <= PRE_ERRS || diff(r->sr, 0x55555555u) <= PRE_ERRS;
		if (pre && !r->in_pre) {
			r->stats.preambles++;
		}
		r->in_pre = pre;
		if (pre) {
			r->pre_bits = PRE_VALID;
		} else if (r->pre_bits != 0) {
			r->pre_bits--;
		}
		unsigned errs = r->pre_bits != 0 ? SYNC_ERRS : 0;
		if (diff(r->sr, PKT_POCSAG_SYNC) <= errs) {
			batch_start(r, false);
		} else if (diff(r->sr, ~PKT_POCSAG_SYNC) <= errs) {
			batch_start(r, true);
		}
		return;
	}
	r->word = (r->word << 1) | ((bit & 1u) ^ (r->inverted ? 1u : 0u));
	if (++r->bits < 32u) {
		return;
	}
	r->bits = 0;
	if (r->at < 16u) {
		codeword(r, r->word);
		r->at++;
	} else if (diff(r->word, PKT_POCSAG_SYNC) <= RESYNC_ERRS) {
		r->at = 0;
		r->stats.syncs++;
	} else {
		batch_lost(r);		// the transmission is over
	}
}

// --- Samples ---

bool pkt_pocsag_baud_ok(uint16_t baud) { return baud == 512u || baud == 1200u || baud == 2400u; }

bool pkt_pocsag_rx_init(pkt_pocsag_rx_t *r, uint16_t baud, void (*page)(void *ctx, const pkt_pocsag_page_t *p), void *ctx)
{
	memset(r, 0, sizeof(*r));
	if (!pkt_pocsag_baud_ok(baud)) {
		return false;
	}
	r->page = page;
	r->ctx = ctx;
	r->step = (uint32_t)(((uint64_t)baud << 32) / PKT_POCSAG_RATE);
	r->box_n = (uint8_t)(PKT_POCSAG_RATE / baud);	// whole samples in a bit: 15, 6 or 3
	return true;
}

void pkt_pocsag_rx(pkt_pocsag_rx_t *r, const int16_t *s, size_t n)
{
	if (r->box_n == 0) {
		return;
	}
	for (size_t k = 0; k < n; k++) {
		r->last = r->sum;
		r->sum += s[k] - r->box[r->box_at];
		r->box[r->box_at] = s[k];
		r->box_at = (uint8_t)(r->box_at + 1u < r->box_n ? r->box_at + 1u : 0u);
		if (!r->in_batch) {
			// The middle over about 20 bits: a carrier off frequency shifts it
			r->mean += (r->sum * (1 << FRAC) - r->mean) / (int32_t)(r->box_n * 20u);
			r->thr = r->mean;
		}
		int32_t thr = r->thr >> FRAC, a = r->last - thr, b = r->sum - thr;
		if ((a > 0) != (b > 0)) {
			// The level changed between the last sample and this one: that is the clock's 0
			uint32_t d = (uint32_t)(a > 0 ? a - b : b - a), m = (uint32_t)(a > 0 ? a : -a);
			uint32_t part = d != 0 ? (uint32_t)(((uint64_t)r->step * m) / d) : 0;
			int32_t e = (int32_t)(r->phase + part);
			r->phase -= (uint32_t)(e / (r->in_batch ? 16 : 4));
		}
		uint32_t was = r->phase;
		r->phase += r->step;
		if (was < HALF && r->phase >= HALF) {
			// The bit's middle lies between the two samples: the sum there
			int32_t v = r->last + (int32_t)(((int64_t)(r->sum - r->last) * (int64_t)(HALF - was)) / (int64_t)r->step);
			unsigned bit = v > thr;
			r->soft[r->soft_at] = v;
			r->soft_at = (uint8_t)((r->soft_at + 1u) & 31u);
			if (r->in_batch) {
				int32_t *lv = bit ? &r->hi : &r->lo;
				*lv += (v * (1 << FRAC) - *lv) / 32;
				r->thr = (r->hi + r->lo) / 2;
			}
			pkt_pocsag_rx_bit(r, bit);
		}
	}
}

void pkt_pocsag_rx_end(pkt_pocsag_rx_t *r)
{
	if (r->in_batch) {
		batch_lost(r);
	}
	r->pre_bits = 0;
	r->in_pre = false;
	r->sr = 0;
}
