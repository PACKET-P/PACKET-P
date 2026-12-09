// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A GFSK 4800 IL2P+CRC burst as 2-level baseband symbols for the debug link's raw air TX: 1 -> dibit 01 (+3),
// 0 -> 11 (-3), four symbols a byte, the first in bits 7-6. gfsk_syms OUT PREAMBLE_BYTES TEXT...
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "il2p.h"

static uint8_t syms[20000];
static size_t ns;
static void sym(unsigned d) { unsigned sh = 6u - 2u * (ns & 3u); syms[ns >> 2] |= (uint8_t)(d << sh); ns++; }
static void byte(uint8_t b) { for (int k = 7; k >= 0; k--) sym((b >> k) & 1 ? 1u : 3u); }
static void addr(uint8_t *p, const char *c, int ssid, int last, int cr)
{
	for (int i = 0; i < 6; i++) p[i] = (uint8_t)((i < (int)strlen(c) ? c[i] : ' ') << 1);
	p[6] = (uint8_t)(0x60 | ssid << 1 | last | (cr ? 0x80 : 0));
}

int main(int argc, char **argv)
{
	int pre = atoi(argv[2]);
	for (int i = 0; i < pre; i++) byte(0x55);
	for (int a = 3; a < argc; a++) {
		uint8_t ax[300];
		size_t n = 0;
		addr(ax, "APZHS1", 0, 0, 1); n += 7;
		addr(ax + n, "2E0SIP", 7, 1, 0); n += 7;
		ax[n++] = 0x03; ax[n++] = 0xF0;
		memcpy(ax + n, argv[a], strlen(argv[a])); n += strlen(argv[a]);
		uint8_t enc[IL2P_ENC_MAX];
		size_t e = il2p_encode(ax, n, true, true, enc, sizeof(enc));
		byte(0xF1); byte(0x5E); byte(0x48);
		for (size_t i = 0; i < e; i++) byte(enc[i]);
		for (int i = 0; i < 4; i++) byte(0x55);
	}
	for (int i = 0; i < 10; i++) byte(0x55);
	FILE *f = fopen(argv[1], "wb");
	fwrite(syms, 1, (ns + 3) / 4, f);
	fclose(f);
	printf("%zu symbols\n", ns);
	return 0;
}
