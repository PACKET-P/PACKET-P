// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The mode table of a radio with AFSK 1200 only (CONFIG_PKT_NON_AFSK=0): 1200A and 1200AI carried, the rest refused
#include <stdio.h>
#include "../src/pkt/pkt_mode.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
	for (uint8_t m = 0; m < PKT_MODE_COUNT; m++) {
		bool afsk = m == PKT_MODE_AFSK1200 || m == PKT_MODE_AFSK1200_IL2P;
		CHECK(pkt_mode_ok(m) == afsk, "mode %u", m);
	}
	for (unsigned v = 0; v < 256; v++) {
		if (v == 'G' || v == 'N')
			continue;	// RadioFoundry's own tags
		pkt_sethw_t s;
		uint8_t b = (uint8_t)v;
		bool afsk = v == 6 || v == 7 || v == 22 || v == 23;
		CHECK(pkt_sethw_parse(&b, 1, &s) == (afsk ? PKT_SETHW_MODE : PKT_SETHW_REFUSED), "SETHW %u", v);
	}
	CHECK(pkt_mode_by_name("1200A") == 6 && pkt_mode_by_name("1200AI") == 7, "the two by name");
	CHECK(pkt_mode_by_name("9600CI") == PKT_MODE_NONE && pkt_mode_by_name("4800GI") == PKT_MODE_NONE &&
	      pkt_mode_by_name("3600QI") == PKT_MODE_NONE && pkt_mode_by_name("9600G") == PKT_MODE_NONE, "no others by name");
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
