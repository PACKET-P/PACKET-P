// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Bit errors of a captured IL2P+CRC frame against the frame that was sent: cap_ber HEXBITS OFFSET INVERT
// The sent frame: the DM-32's status packet (2E0SIP-7 > APRDF3 via WIDE1-1,WIDE2-1, info from argv[4])
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "il2p.h"

static void addr(uint8_t *p, const char *c, int ssid, int last, int cr)
{
	for (int i = 0; i < 6; i++) p[i] = (uint8_t)((i < (int)strlen(c) ? c[i] : ' ') << 1);
	p[6] = (uint8_t)(0x60 | ssid << 1 | last | (cr ? 0x80 : 0));
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "r");
	static char hex[4096];
	size_t hn = fread(hex, 1, sizeof(hex) - 1, f);
	fclose(f);
	int off = atoi(argv[2]), inv = atoi(argv[3]);
	static uint8_t bits[16384];
	int nb = 0;
	for (size_t i = 0; i + 1 < hn; i += 2) {
		unsigned v;
		sscanf(hex + i, "%2x", &v);
		for (int k = 7; k >= 0; k--) bits[nb++] = (uint8_t)(((v >> k) & 1) ^ inv);
	}
	uint8_t ax[300];
	size_t n = 0;
	addr(ax + n, "APRDF3", 0, 0, 1); n += 7;
	addr(ax + n, "2E0SIP", 7, 0, 0); n += 7;
	addr(ax + n, "WIDE1", 1, 0, 0); n += 7;
	addr(ax + n, "WIDE2", 1, 1, 0); n += 7;
	ax[n++] = 0x03; ax[n++] = 0xF0;
	memcpy(ax + n, argv[4], strlen(argv[4])); n += strlen(argv[4]);
	uint8_t enc[IL2P_ENC_MAX];
	size_t e = il2p_encode(ax, n, true, true, enc, sizeof(enc));
	int start = off + 24, errs = 0, total = 0, first_err = -1;
	int per[8] = {0};
	for (size_t i = 0; i < e * 8 && start + (int)i < nb; i++) {
		int want = (enc[i / 8] >> (7 - i % 8)) & 1;
		int got = bits[start + i];
		total++;
		if (want != got) { errs++; if (first_err < 0) first_err = (int)i; per[i * 8 / (e * 8)]++; }
	}
	printf("sent %zu bytes encoded (%zu bits); compared %d bits: %d errors (BER %.3f), first at bit %d\n", e, e * 8,
	       total, errs, total ? (double)errs / total : 0, first_err);
	printf("errors by eighth of the frame:");
	for (int i = 0; i < 8; i++) printf(" %d", per[i]);
	printf("\n");
	// Decode what arrived
	uint8_t rx[IL2P_ENC_MAX];
	for (size_t i = 0; i < e && start + (int)(i * 8 + 7) < nb; i++) {
		uint8_t b = 0;
		for (int k = 0; k < 8; k++) b = (uint8_t)(b << 1 | bits[start + i * 8 + k]);
		rx[i] = b;
	}
	il2p_hdr_t h;
	int rest = il2p_header(rx, true, &h);
	printf("header: %s (rest %d)\n", rest < 0 ? "uncorrectable" : "ok", rest);
	if (rest >= 0) {
		uint8_t out[IL2P_AX25_MAX];
		int fixed = 0;
		int k = il2p_frame(&h, rx + IL2P_HDR_ENC, true, out, sizeof(out), &fixed);
		printf("frame: %s (%d bytes, %d fixed)\n", k < 0 ? "uncorrectable" : "decoded", k, fixed);
	}
	return 0;
}
