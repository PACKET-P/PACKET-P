// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The packet modes by NinoTNC number, what this radio carries them on, and KISS SETHW (command 6) parsing.
//
// SETHW, one byte: NinoTNC's numbers, 0-14 saved, 16-30 the same mode until restart (NinoTNC's "temporary"); 15, 31
// and above are refused. Any other length, and RadioFoundry's own SETHW frames ('G' APRS-IS line, 'N' NMEA), are
// not ours.
//
// NinoTNC's mode 0 (GFSK 9600 AX.25, G3RUH) is PKT_MODE_G3RUH here, 15 on the radio: its records use 0 for "none"
// (the APRS modem's and the Packet settings' saved bytes, a temporary SETHW mode, a channel override) and a DMR channel's
// color code 0 must not read as a packet mode. SETHW 0 and 16 reach it; NinoTNC's 15 and 31 are refused as before.
// A board with its own table (PKT_MODE_TABLE_EXTERNAL: the MMDVM_HS hat) keeps it at 0.
#ifndef PKT_MODE_H
#define PKT_MODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	PKT_MODE_C4FSK19200 = 1,	// NinoTNC's C4FSK 19200 IL2P
	PKT_MODE_GFSK9600 = 2,		// NinoTNC's GFSK 9600 IL2P
	PKT_MODE_C4FSK9600 = 3,
	PKT_MODE_GFSK4800 = 4,
	PKT_MODE_QPSK3600 = 5,
	PKT_MODE_AFSK1200 = 6,		// RadioFoundry's APRS AFSK (AX.25 HDLC): the default
	PKT_MODE_AFSK1200_IL2P = 7,
#ifdef PKT_MODE_TABLE_EXTERNAL
	PKT_MODE_G3RUH = 0,
#else
	PKT_MODE_G3RUH = 15,		// NinoTNC's GFSK 9600 AX.25 (mode 0; SETHW 0 and 16): see above
#endif
	PKT_MODE_COUNT = 16,
	PKT_MODE_NONE = 0xFF,
};

typedef enum {
	PKT_PATH_NONE,		// not carried
	PKT_PATH_AFSK,		// RadioFoundry's AFSK tone path (voice settings)
	PKT_PATH_VOICE,		// FM audio, voice settings: 8 kHz PCM through the prompt FIFO, the FM receive copy
	PKT_PATH_FLAT,		// FM audio with the band-pass and pre-emphasis off
	PKT_PATH_BASEBAND,	// the HR_C7000's 4FSK, through an air interface session
} pkt_path_t;

typedef struct {
	const char *name;	// short, for menus and the debug link
	uint8_t path;		// pkt_path_t
	bool il2p;		// IL2P+CRC (else AX.25 HDLC)
} pkt_mode_info_t;

// NinoTNC's number to this radio's (0 is PKT_MODE_G3RUH) and back
static inline uint8_t pkt_mode_from_nino(uint8_t n)
{
	return n == 0u ? (uint8_t)PKT_MODE_G3RUH : n;
}
static inline uint8_t pkt_mode_nino(uint8_t m)
{
	return m == (uint8_t)PKT_MODE_G3RUH ? 0u : m;
}

// The mode's facts; name "-" and PKT_PATH_NONE for a NinoTNC mode this radio can't carry, NULL past the table
const pkt_mode_info_t *pkt_mode_info(uint8_t mode);
// A carried mode's short name, baud + modulation + I for IL2P, for the radio's screens: "19200CI" (C4FSK 19200 IL2P), "9600CI" (C4FSK 9600 IL2P),
// "9600GI" (GFSK 9600 IL2P), "9600G" (GFSK 9600 AX.25, G3RUH), "4800GI" (GFSK), "3600QI" (QPSK), "1200AI" (AFSK
// IL2P), "1200A" (AFSK AX.25); "-" for any other
const char *pkt_mode_short(uint8_t mode);
// A carried mode from its short name or the serial terminal's older word (C4FSK, GFSK, QPSK, AFSK, IL2P, G3RUH),
// upper case; PKT_MODE_NONE for neither, or for a mode this build doesn't carry (CONFIG_PKT_FAST, CONFIG_PKT_NON_AFSK)
uint8_t pkt_mode_by_name(const char *s);
static inline bool pkt_mode_ok(uint8_t mode)
{
	const pkt_mode_info_t *m = pkt_mode_info(mode);
	return m != NULL && m->path != PKT_PATH_NONE;
}
// Whether the mode needs a 25 kHz channel: the 9600 symbol/s modes and C4FSK 9600, whose outer deviation the narrow
// receive filter clips (docs/RX-DIRECT-PLAN.md). GFSK 4800, QPSK 3600 and AFSK 1200 fit 12.5 kHz. A PACKET channel's
// bandwidth is this, whatever its record says
static inline bool pkt_mode_wide(uint8_t mode)
{
	return mode == PKT_MODE_C4FSK19200 || mode == PKT_MODE_GFSK9600 || mode == PKT_MODE_C4FSK9600 ||
	       mode == PKT_MODE_G3RUH;
}

typedef enum {
	PKT_SETHW_NOT_OURS,	// another SETHW (RadioFoundry's tags): leave it to them
	PKT_SETHW_MODE,		// mode, persist
	PKT_SETHW_REFUSED,	// a mode number this radio can't carry
} pkt_sethw_kind_t;

typedef struct {
	uint8_t mode;
	bool persist;
} pkt_sethw_t;

pkt_sethw_kind_t pkt_sethw_parse(const uint8_t *p, size_t n, pkt_sethw_t *out);

#ifdef __cplusplus
}
#endif

#endif
