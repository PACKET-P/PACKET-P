// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A small zlib compressor (pkt_deflate.h), written from RFC 1950 and RFC 1951
#include "pkt_deflate.h"

#include <string.h>

#include "tinf.h"		// tinf_adler32

#define MIN_MATCH	3u
#define MAX_MATCH	258u
#define WINDOW		32768u

typedef struct {
	uint8_t *out;
	size_t cap, n;
	uint32_t bits;
	unsigned nbits;
	int err;
} bw_t;

static void put_bits(bw_t *b, uint32_t v, unsigned n)	// LSB first, as deflate packs everything but Huffman codes
{
	b->bits |= v << b->nbits;
	b->nbits += n;
	while (b->nbits >= 8) {
		if (b->n >= b->cap)
			b->err = 1;
		else
			b->out[b->n++] = (uint8_t)b->bits;
		b->bits >>= 8;
		b->nbits -= 8;
	}
}

static void put_code(bw_t *b, uint32_t code, unsigned len)	// a Huffman code: its first bit first
{
	uint32_t r = 0;
	for (unsigned i = 0; i < len; i++)
		r |= ((code >> i) & 1u) << (len - 1u - i);
	put_bits(b, r, len);
}

// The fixed literal / length code (RFC 1951 3.2.6)
static void put_sym(bw_t *b, unsigned s)
{
	if (s < 144)
		put_code(b, 0x30u + s, 8);
	else if (s < 256)
		put_code(b, 0x190u + (s - 144u), 9);
	else if (s < 280)
		put_code(b, s - 256u, 7);
	else
		put_code(b, 0xC0u + (s - 280u), 8);
}

static const uint16_t len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
				       99, 115, 131, 163, 195, 227, 258 };
static const uint8_t len_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5,
				       5, 0 };
static const uint16_t dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
					1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t dist_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
					12, 12, 13, 13 };

static void put_match(bw_t *b, unsigned len, unsigned dist)
{
	unsigned i = 28;
	while (len_base[i] > len)
		i--;
	put_sym(b, 257u + i);
	put_bits(b, len - len_base[i], len_extra[i]);
	unsigned d = 29;
	while (dist_base[d] > dist)
		d--;
	put_code(b, d, 5);
	put_bits(b, dist - dist_base[d], dist_extra[d]);
}

static unsigned hash3(const uint8_t *p)
{
	return ((unsigned)p[0] * 2654435761u ^ (unsigned)p[1] * 40503u ^ p[2]) % PKT_DEFLATE_HASH;
}

typedef struct {
	const uint8_t *in;
	size_t n;
	uint16_t *head, *prev;		// position + 1 of the latest with a hash / the one before with the same, 0 none
} lz_t;

static void insert(lz_t *z, size_t i)
{
	if (i + MIN_MATCH > z->n)
		return;
	unsigned h = hash3(z->in + i);
	z->prev[i] = z->head[h];
	z->head[h] = (uint16_t)(i + 1);
}

// The longest match for position i among the positions inserted (the nearest of equal lengths)
static unsigned longest(const lz_t *z, size_t i, unsigned *dist)
{
	if (i + MIN_MATCH > z->n)
		return 0;
	size_t max = z->n - i < MAX_MATCH ? z->n - i : MAX_MATCH;
	unsigned best = 0;
	size_t cand = z->head[hash3(z->in + i)];
	for (unsigned tries = 0; cand != 0 && tries < PKT_DEFLATE_CHAIN; tries++) {
		size_t c = cand - 1, k = 0;
		if (i - c > WINDOW)
			break;
		while (k < max && z->in[c + k] == z->in[i + k])
			k++;
		if (k > best) {
			best = (unsigned)k;
			*dist = (unsigned)(i - c);
			if (k == max)
				break;
		}
		cand = z->prev[c];
	}
	return best >= MIN_MATCH ? best : 0;
}

size_t pkt_zlib_compress(const uint8_t *in, size_t n, uint8_t *out, size_t cap, uint16_t *work)
{
	bw_t b = { out, cap, 0, 0, 0, 0 };
	if (n > PKT_DEFLATE_MAXIN)
		return 0;
	lz_t z = { in, n, work, work + PKT_DEFLATE_HASH };
	memset(work, 0, PKT_DEFLATE_HASH * sizeof work[0]);
	put_bits(&b, 0x78, 8);		// CM 8 (deflate), a 32 KB window
	put_bits(&b, 0x01, 8);		// no dictionary, the fastest level; (0x78 << 8 | 0x01) % 31 == 0
	put_bits(&b, 1, 1);		// BFINAL
	put_bits(&b, 1, 2);		// BTYPE 01: the fixed codes
	size_t i = 0;
	while (i < n) {
		unsigned dist = 0, len = longest(&z, i, &dist);
		insert(&z, i);
		if (len != 0 && i + 1 < n) {
			unsigned d2 = 0, l2 = longest(&z, i + 1, &d2);	// lazy: a longer match one on wins over this one
			if (l2 > len) {
				put_sym(&b, in[i++]);
				continue;
			}
		}
		if (len == 0) {
			put_sym(&b, in[i++]);
			continue;
		}
		put_match(&b, len, dist);
		for (size_t k = 1; k < len; k++)
			insert(&z, i + k);
		i += len;
	}
	put_sym(&b, 256);		// end of block
	if (b.nbits != 0)
		put_bits(&b, 0, 8u - b.nbits);
	uint32_t a = tinf_adler32(in, (unsigned int)n);
	for (int s = 24; s >= 0; s -= 8)
		put_bits(&b, (a >> s) & 0xFFu, 8);
	return b.err ? 0 : b.n;
}
