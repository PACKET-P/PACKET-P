// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Mode table and SETHW parsing
#include <stdio.h>
#include <string.h>
#include "../src/pkt/pkt_mode.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static pkt_sethw_kind_t one(uint8_t v, pkt_sethw_t *s)
{
	return pkt_sethw_parse(&v, 1, s);
}

int main(void)
{
	pkt_sethw_t s;
	CHECK(one(3, &s) == PKT_SETHW_MODE && s.mode == 3 && s.persist, "Nino 3 saved");
	CHECK(one(19, &s) == PKT_SETHW_MODE && s.mode == 3 && !s.persist, "Nino 19 temporary");
	CHECK(one(4, &s) == PKT_SETHW_MODE && s.mode == 4, "GFSK");
	CHECK(one(21, &s) == PKT_SETHW_MODE && s.mode == 5 && !s.persist, "QPSK temporary");
	CHECK(one(6, &s) == PKT_SETHW_MODE && s.mode == 6, "AFSK");
	CHECK(one(23, &s) == PKT_SETHW_MODE && s.mode == 7, "AFSK IL2P temporary");
	CHECK(one(1, &s) == PKT_SETHW_MODE && s.mode == PKT_MODE_C4FSK19200 && s.persist, "Nino 1: 19200CI saved");
	CHECK(one(2, &s) == PKT_SETHW_MODE && s.mode == PKT_MODE_GFSK9600 && s.persist, "Nino 2: 9600GI saved");
	CHECK(one(0, &s) == PKT_SETHW_MODE && s.mode == PKT_MODE_G3RUH && s.persist, "Nino 0: G3RUH saved");
	CHECK(one(16, &s) == PKT_SETHW_MODE && s.mode == PKT_MODE_G3RUH && !s.persist, "16: G3RUH temporary");
	CHECK(PKT_MODE_G3RUH == 15 && pkt_mode_from_nino(0) == 15 && pkt_mode_nino(15) == 0 && pkt_mode_from_nino(3) == 3 &&
	      pkt_mode_nino(3) == 3, "NinoTNC's 0 is 15 here");
	CHECK(one(17, &s) == PKT_SETHW_MODE && s.mode == PKT_MODE_C4FSK19200 && !s.persist, "17: C4FSK 19200 IL2P temporary");
	CHECK(one(18, &s) == PKT_SETHW_MODE && s.mode == PKT_MODE_GFSK9600 && !s.persist, "18: GFSK 9600 IL2P temporary");
	CHECK(one(8, &s) == PKT_SETHW_REFUSED && one(14, &s) == PKT_SETHW_REFUSED, "HF modes refused");
	CHECK(one(15, &s) == PKT_SETHW_REFUSED && one(31, &s) == PKT_SETHW_REFUSED && one(200, &s) == PKT_SETHW_REFUSED,
	      "15, 31, 200 refused");
	CHECK(pkt_sethw_parse((const uint8_t *)"\x80\x40\x60", 3, &s) == PKT_SETHW_NOT_OURS && s.mode == 0 && !s.persist,
	      "three bytes not ours");
	CHECK(pkt_sethw_parse((const uint8_t *)"\x01\x02", 2, &s) == PKT_SETHW_NOT_OURS, "two bytes not ours");
	CHECK(pkt_sethw_parse((const uint8_t *)"GM0ABC>APRS:hi", 14, &s) == PKT_SETHW_NOT_OURS, "G tag");
	CHECK(pkt_sethw_parse((const uint8_t *)"N$G", 3, &s) == PKT_SETHW_NOT_OURS, "N tag of three bytes");
	CHECK(pkt_sethw_parse((const uint8_t *)"", 0, &s) == PKT_SETHW_NOT_OURS, "empty");
	CHECK(strcmp(pkt_mode_short(3), "9600CI") == 0 && strcmp(pkt_mode_short(4), "4800GI") == 0 &&
	      strcmp(pkt_mode_short(5), "3600QI") == 0 && strcmp(pkt_mode_short(7), "1200AI") == 0 &&
	      strcmp(pkt_mode_short(6), "1200A") == 0 && strcmp(pkt_mode_short(1), "19200CI") == 0 &&
	      strcmp(pkt_mode_short(0), "-") == 0, "short names");
	CHECK(pkt_mode_by_name("19200CI") == 1, "19200CI by name");
	CHECK(pkt_mode_by_name("9600CI") == 3 && pkt_mode_by_name("4800GI") == 4 && pkt_mode_by_name("3600QI") == 5 &&
	      pkt_mode_by_name("1200AI") == 7 && pkt_mode_by_name("1200A") == 6, "by short name");
	CHECK(pkt_mode_by_name("C4FSK") == 3 && pkt_mode_by_name("GFSK") == 4 && pkt_mode_by_name("QPSK") == 5 &&
	      pkt_mode_by_name("AFSK") == 6 && pkt_mode_by_name("IL2P") == 7, "by the older words");
	CHECK(pkt_mode_by_name("9600G") == PKT_MODE_G3RUH && pkt_mode_by_name("G3RUH") == PKT_MODE_G3RUH &&
	      strcmp(pkt_mode_short(PKT_MODE_G3RUH), "9600G") == 0 && strcmp(pkt_mode_info(PKT_MODE_G3RUH)->name, "GFSK 9600") == 0 &&
	      !pkt_mode_info(PKT_MODE_G3RUH)->il2p, "9600G (G3RUH)");
	CHECK(pkt_mode_by_name("9600") == PKT_MODE_NONE && pkt_mode_by_name("") == PKT_MODE_NONE &&
	      pkt_mode_by_name("1200") == PKT_MODE_NONE, "not a mode");
	CHECK(pkt_mode_info(16) == NULL && pkt_mode_ok(3) && pkt_mode_ok(15) && !pkt_mode_ok(0), "table bounds");
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
