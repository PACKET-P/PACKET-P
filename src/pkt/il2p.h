// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// IL2P (Improved Layer 2 Protocol, N. Carrillo KK4HEJ, spec draft 0.6) with the NinoTNC CRC trailer ("IL2Pc").
//
// What goes on air after the modem's preamble and the 24-bit sync word 0xF15E48:
//   header   13 bytes, scrambled, RS(15,13): 15 bytes
//   payload  0..1023 bytes in 1..5 blocks, each scrambled and RS protected (16 parity bytes a block at max FEC)
//   CRC      optional: the AX.25 FCS of the decoded frame as four Hamming(7,4) codewords, high nibble first
//
// A type 1 header carries a two-address AX.25 frame's addresses, control and PID itself (the payload is the info
// field); every other frame is type 0 (the payload is the whole AX.25 frame). Frames here are AX.25 without FCS,
// as KISS and RadioFoundry's ax25.c carry them.
//
// No allocation, no RTOS, no board calls: host tests run it as it is.
#ifndef PKT_IL2P_H
#define PKT_IL2P_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IL2P_SYNC_WORD		0xF15E48u
#define IL2P_HDR_BYTES		13u
#define IL2P_HDR_ENC		15u	// with its two RS parity bytes
#define IL2P_CRC_BYTES		4u
#define IL2P_PAYLOAD_MAX	1023u
#define IL2P_BLOCKS_MAX		5u
// The longest encoded frame after the sync word: header, 1023 payload bytes + 5 x 16 parity, CRC
#define IL2P_ENC_MAX		(IL2P_HDR_ENC + IL2P_PAYLOAD_MAX + IL2P_BLOCKS_MAX * 16u + IL2P_CRC_BYTES)
// The longest AX.25 frame a type 1 header rebuilds: 16 header bytes + 1023
#define IL2P_AX25_MAX		(16u + IL2P_PAYLOAD_MAX)

// Encode an AX.25 frame (no FCS). max_fec: 16 parity bytes a payload block (what NinoTNC sends); crc: append the
// trailer. Returns the encoded length, 0 when the frame can't be sent (too short, too long, or out too small)
size_t il2p_encode(const uint8_t *ax25, size_t n, bool max_fec, bool crc, uint8_t *out, size_t max);

// A received header, corrected and unscrambled
typedef struct {
	uint8_t hdr[IL2P_HDR_BYTES];
	bool type1;
	bool max_fec;
	uint16_t payload;	// payload bytes (decoded)
	uint16_t enc_payload;	// ... as on air, with their parity
	uint8_t blocks;
	uint8_t fixed;		// header symbols the RS decoder corrected
} il2p_hdr_t;

// The first 15 bytes after the sync word. Returns the number of bytes that follow it on air (encoded payload, plus the
// CRC trailer when crc), or -1 when the header is beyond repair or describes no valid frame
int il2p_header(const uint8_t enc[IL2P_HDR_ENC], bool crc, il2p_hdr_t *h);

// The rest of the frame (h->enc_payload bytes, then IL2P_CRC_BYTES when crc). Writes the AX.25 frame (no FCS) and
// returns its length, or -1: a block beyond repair, a CRC mismatch, or out too small. fixed (may be NULL): symbols
// corrected in the payload blocks
int il2p_frame(const il2p_hdr_t *h, const uint8_t *enc, bool crc, uint8_t *ax25, size_t max, int *fixed);

// Building blocks, exposed for the tests
void il2p_scramble(const uint8_t *in, uint8_t *out, size_t n);
void il2p_descramble(const uint8_t *in, uint8_t *out, size_t n);
// RS over GF(256) (poly 0x11D, first root 1, primitive element 2), nroots 2, 4, 6, 8 or 16. block: data then
// parity, n bytes in all (a shortened code). encode writes the parity after the data; decode corrects in place and
// returns the symbols corrected, or -1
void il2p_rs_encode(uint8_t *block, size_t n, unsigned nroots);
int il2p_rs_decode(uint8_t *block, size_t n, unsigned nroots);
uint16_t il2p_fcs(const uint8_t *p, size_t n);
uint8_t il2p_hamming_enc(uint8_t nibble);
uint8_t il2p_hamming_dec(uint8_t code);

#ifdef __cplusplus
}
#endif

#endif
