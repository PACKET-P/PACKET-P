// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A small zlib compressor for the WhatsPac client's outgoing frames (pkt_wps.c; docs/WHATSPAC-PLAN.md): one deflate
// block with the fixed Huffman codes (RFC 1951 3.2.6), LZ77 matches found through hash chains of three bytes, with
// one step of lazy matching, in the zlib wrapper (RFC 1950: header, Adler-32). Inflate is tinf's (tinf.h).
#ifndef PKT_DEFLATE_H
#define PKT_DEFLATE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PKT_DEFLATE_HASH	256u	// hash heads
#define PKT_DEFLATE_MAXIN	1024u	// the longest input (a frame we send is at most PKT_WPS_TX)
#define PKT_DEFLATE_WORK	(PKT_DEFLATE_HASH + PKT_DEFLATE_MAXIN)	// uint16_t entries of the work table
#define PKT_DEFLATE_CHAIN	64u	// candidates tried a position

// in[0..n) as zlib data into out; the length, 0 if it didn't fit in cap or n is past PKT_DEFLATE_MAXIN. work:
// PKT_DEFLATE_WORK entries, any content
size_t pkt_zlib_compress(const uint8_t *in, size_t n, uint8_t *out, size_t cap, uint16_t *work);

#ifdef __cplusplus
}
#endif

#endif
