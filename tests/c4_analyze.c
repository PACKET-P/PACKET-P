// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// What the soft modem made of a C4FSK capture, symbol by symbol, against the symbols the frame should have: for each
// place the sync matches, which of the header's and payload's symbols came out wrong and their soft values.
//   c4_analyze FILE.s16 CONTROL TEXT [counts_per_khz]     (an I frame 2E0SIP <- 2E0SIP-11, TEXT + CR)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/air/air_softmodem.h"
#include "core/air/air_syms.h"
#include "core/pkt/pkt_air.h"

#define MAXS 400000
static uint8_t hard[MAXS];
static int8_t soft[MAXS];
static uint32_t nrx;

static void on_chunk(const air_chunk_t *c, void *ctx)
{
	(void)ctx;
	for (uint16_t i = 0; i < c->nsyms && nrx < MAXS; i++) {
		hard[nrx] = air_sym_get(c->hard, i);
		soft[nrx] = c->soft ? c->soft[i] : 0;
		nrx++;
	}
}

static void call(uint8_t *a, const char *c, int ssid, int last, int cbit)
{
	size_t l = strlen(c);
	for (int i = 0; i < 6; i++)
		a[i] = (uint8_t)((i < (int)l ? c[i] : ' ') << 1);
	a[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0) | (cbit ? 0x80 : 0));
}

int main(int argc, char **argv)
{
	if (argc < 4)
		return 2;
	FILE *f = fopen(argv[1], "rb");
	static int16_t s[MAXS];
	size_t n = fread(s, 2, MAXS, f);
	fclose(f);
	uint16_t cpk = argc > 4 ? (uint16_t)atoi(argv[4]) : 0;
	// The frame's symbols as sent
	uint8_t fr[96];
	call(fr, "2E0SIP", 0, 0, 1);
	call(fr + 7, "2E0SIP", 11, 1, 0);
	size_t fl = 14;
	fr[fl++] = (uint8_t)strtol(argv[2], NULL, 16);
	fr[fl++] = 0xF0;
	size_t tl = strlen(argv[3]);
	memcpy(fr + fl, argv[3], tl);
	fl += tl;
	fr[fl++] = '\r';
	static uint8_t tx[4096];
	const uint8_t *fp[1] = {fr};
	size_t ns = pkt_air_tx_build(&pkt_air_c4fsk9600, fp, &fl, 1, 0, tx, sizeof tx);
	// [8 preamble bytes = 32 symbols][16 sync][IL2P...][10 spacer bytes]
	const uint32_t SYNC_AT = 32, BODY = (uint32_t)ns - 32u - 40u;
	static air_softmodem_t sm;
	air_softmodem_rx_open(&sm, &pkt_air_c4fsk9600.profile, 8000, cpk, 0, on_chunk, NULL);
	for (size_t at = 0; at < n; at += 256)
		air_softmodem_rx(&sm, s + at, (uint16_t)(n - at < 256 ? n - at : 256), 0x10000000u + (uint32_t)at * 125u);
	printf("%u symbols received; the frame is %u symbols after its sync (header 60)\n", nrx, BODY - 16u);
	for (uint32_t i = 0; i + BODY < nrx; i++) {
		unsigned e = 0;
		for (uint32_t k = 0; k < 16; k++)
			e += hard[i + k] != air_sym_get(tx, (uint16_t)(SYNC_AT + k));
		if (e > 2)
			continue;
		unsigned eh = 0, eb = 0;
		char line[2048];
		size_t ln = 0;
		for (uint32_t k = 16; k < BODY; k++) {
			uint8_t want = air_sym_get(tx, (uint16_t)(SYNC_AT + k));
			if (hard[i + k] != want) {
				if (k < 76)
					eh++;
				else
					eb++;
				if (ln < sizeof line - 40)
					ln += (size_t)snprintf(line + ln, sizeof line - ln, " %u:%+d->%+d(%d)", k - 16,
							       air_sym_level(want), air_sym_level(hard[i + k]), soft[i + k]);
			}
		}
		line[ln] = 0;
		printf("sync at %u (%u sync errors): header errors %u, payload errors %u;%s\n", i, e, eh, eb, line);
		// The soft value each sent level came out at, on average (and its spread): the slicer's view of the levels
		double sum[4] = { 0 }, sq[4] = { 0 };
		unsigned cnt[4] = { 0 };
		for (uint32_t k = 0; k < BODY; k++) {
			uint8_t want = air_sym_get(tx, (uint16_t)(SYNC_AT + k));
			int lv = air_sym_level(want);
			int c = lv == 3 ? 0 : lv == 1 ? 1 : lv == -1 ? 2 : 3;
			sum[c] += soft[i + k];
			sq[c] += (double)soft[i + k] * soft[i + k];
			cnt[c]++;
		}
		printf("   levels:");
		static const char *const nm[4] = { "+3", "+1", "-1", "-3" };
		for (int c = 0; c < 4; c++) {
			double m = cnt[c] ? sum[c] / cnt[c] : 0, sd = cnt[c] ? sq[c] / cnt[c] - m * m : 0;
			printf(" %s %.1f (sd %.1f, n %u)", nm[c], m, sd > 0 ? __builtin_sqrt(sd) : 0, cnt[c]);
		}
		printf("\n");
		i += BODY;
	}
	return 0;
}
