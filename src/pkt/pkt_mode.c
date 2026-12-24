// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Packet modes and SETHW (pkt_mode.h)
#include "pkt_mode.h"

#include <string.h>

// A radio with other paths (the MMDVM_HS hat) builds with PKT_MODE_TABLE_EXTERNAL and gives its own pkt_mode_info()
#ifndef PKT_MODE_TABLE_EXTERNAL
// The 9600 symbol/s modes (19200CI, 9600GI, 9600G) need the board's fast receive copy and its FM-keyed modulator;
// CONFIG_PKT_FAST=0 (a board without them: the RT3S, docs/RT3S-PORT-PLAN.md) leaves them uncarried
#ifndef CONFIG_PKT_FAST
#define CONFIG_PKT_FAST 1
#endif
// The modes past AFSK 1200; CONFIG_PKT_NON_AFSK=0 (a radio nobody has tried them on: the DM-1701, docs/DM1701-PORT-PLAN.md)
// leaves 1200A and 1200AI only
#ifndef CONFIG_PKT_NON_AFSK
#define CONFIG_PKT_NON_AFSK 1
#endif
#define FAST_PATH (CONFIG_PKT_FAST && CONFIG_PKT_NON_AFSK ? PKT_PATH_BASEBAND : PKT_PATH_NONE)
#define SLOW_PATH(p) (CONFIG_PKT_NON_AFSK ? (p) : PKT_PATH_NONE)
static const pkt_mode_info_t modes[PKT_MODE_COUNT] = {
	[0] = {"-", PKT_PATH_NONE, false},	// NinoTNC's mode 0 (GFSK 9600 AX.25) is held at PKT_MODE_G3RUH (pkt_mode.h)
	[PKT_MODE_C4FSK19200] = {"C4FSK 19200", FAST_PATH, true},	// 9600 symbols/s: the 32 kHz copy, the FM-keyed modulator
	[2] = {"GFSK 9600 IL2P", FAST_PATH, true},	// framed as 4: the receive copy at 32 kHz, the FM-keyed modulator
	[PKT_MODE_C4FSK9600] = {"C4FSK 9600", SLOW_PATH(PKT_PATH_BASEBAND), true},
	[PKT_MODE_GFSK4800] = {"GFSK 4800", SLOW_PATH(PKT_PATH_BASEBAND), true},	// the flat copy; TX the software modulator (CONFIG_PKT_GFSK_SOFT) or the PHY
	[PKT_MODE_QPSK3600] = {"QPSK 3600", SLOW_PATH(PKT_PATH_VOICE), true},
	[PKT_MODE_AFSK1200] = {"AFSK 1200", PKT_PATH_AFSK, false},
	[PKT_MODE_AFSK1200_IL2P] = {"AFSK 1200 IL2P", PKT_PATH_AFSK, true},
	// The HF modes (BPSK 300/1200, QPSK 600/2400, AFSK 300): later, if ever
	[8] = {"BPSK 300", PKT_PATH_NONE, true},
	[9] = {"QPSK 600", PKT_PATH_NONE, true},
	[10] = {"BPSK 1200", PKT_PATH_NONE, true},
	[11] = {"QPSK 2400", PKT_PATH_NONE, true},
	[12] = {"AFSK 300", PKT_PATH_NONE, false},
	[13] = {"AFSK 300 IL2P", PKT_PATH_NONE, true},
	[14] = {"AFSK 300 IL2Pc", PKT_PATH_NONE, true},
	// G3RUH: mode 2's modulation (the 24 kHz copy, the FM-keyed modulator) with HDLC, NRZI and the scrambler
	[PKT_MODE_G3RUH] = {"GFSK 9600", FAST_PATH, false},
};

const pkt_mode_info_t *pkt_mode_info(uint8_t mode)
{
	return mode < PKT_MODE_COUNT ? &modes[mode] : NULL;
}

// Baud, then the modulation's letter (C4FSK, GFSK, QPSK, AFSK), then I for IL2P: the user's names; NinoTNC's papers
// name modes only in full ("9600 GFSK IL2Pc")
static const struct { const char *name, *old; uint8_t mode; } names[] = {
	{ "19200CI", "C4FSK19200", PKT_MODE_C4FSK19200 }, { "9600CI", "C4FSK", PKT_MODE_C4FSK9600 }, { "4800GI", "GFSK", PKT_MODE_GFSK4800 }, { "9600GI", "GFSK9600", PKT_MODE_GFSK9600 },
	{ "9600G", "G3RUH", PKT_MODE_G3RUH }, { "3600QI", "QPSK", PKT_MODE_QPSK3600 }, { "1200AI", "IL2P", PKT_MODE_AFSK1200_IL2P },
	{ "1200A", "AFSK", PKT_MODE_AFSK1200 },
};

const char *pkt_mode_short(uint8_t mode)
{
	for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
		if (names[i].mode == mode)
			return names[i].name;
	return "-";
}

uint8_t pkt_mode_by_name(const char *s)
{
	for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
		if (strcmp(s, names[i].name) == 0 || strcmp(s, names[i].old) == 0)
			return pkt_mode_ok(names[i].mode) ? names[i].mode : (uint8_t)PKT_MODE_NONE;
	return PKT_MODE_NONE;
}
#endif

pkt_sethw_kind_t pkt_sethw_parse(const uint8_t *p, size_t n, pkt_sethw_t *out)
{
	memset(out, 0, sizeof(*out));
	if (n == 0 || p[0] == 'G' || p[0] == 'N') {
		return PKT_SETHW_NOT_OURS;
	}
	if (n != 1) {
		return PKT_SETHW_NOT_OURS;
	}
	uint8_t v = p[0];
	out->persist = v < 16u;
	out->mode = pkt_mode_from_nino((uint8_t)(v & 0x0Fu));
	if (v >= 32u || (v & 0x0Fu) == 15u || out->mode >= PKT_MODE_COUNT || !pkt_mode_ok(out->mode)) {
		return PKT_SETHW_REFUSED;
	}
	return PKT_SETHW_MODE;
}
