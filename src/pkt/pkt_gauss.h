// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The software modulators' Gaussian pulses for a board's hal_afsk_t.c4_start (the RT3S's
// boards/uv380_family/softtx_uvf.c; the same values as the DM-32's platform/hrc7000/air_softtx.c): a rectangular symbol
// through a Gaussian, 32 samples a symbol over five symbols, tau = (j - 80) / 32 symbols from the symbol's centre. For
// phase f (0-31) the window's symbols i + 2 .. i - 2 take taps f, f + 32, f + 64, f + 96 and f + 128, which sum to
// 16384 (Q14) at every phase, within 0.1 %
#ifndef PKT_GAUSS_H
#define PKT_GAUSS_H

#include <stdint.h>

#define PKT_GAUSS_PHASES	32u
#define PKT_GAUSS_TAPS		160u

// BT 0.6 (NinoTNC's C4FSK)
static const int16_t pkt_gauss06[PKT_GAUSS_TAPS] = {
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	1, 1, 2, 3, 6, 9, 15, 24, 38, 59, 89, 133, 194, 278, 392, 542, 736, 983, 1291, 1666, 2116, 2644, 3250, 3934,
	4689, 5506, 6374, 7278, 8199, 9119, 10021, 10888, 11704, 12456, 13136, 13739, 14262, 14705, 15073, 15369,
	15601, 15773, 15892, 15961, 15984, 15961, 15892, 15773, 15601, 15369, 15073, 14705, 14262, 13739, 13136,
	12456, 11704, 10888, 10021, 9119, 8199, 7278, 6374, 5506, 4689, 3934, 3250, 2644, 2116, 1666, 1291, 983, 736,
	542, 392, 278, 194, 133, 89, 59, 38, 24, 15, 9, 6, 3, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

// BT 0.5 (NinoTNC's GFSK 4800 and 9600; its simulator's gauss2fsk_4800.ini)
static const int16_t pkt_gauss05[PKT_GAUSS_TAPS] = {
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 3, 5,
	8, 12, 18, 26, 38, 55, 78, 109, 150, 205, 277, 369, 485, 630, 809, 1026, 1287, 1594, 1952, 2364, 2830, 3351,
	3926, 4550, 5219, 5927, 6664, 7422, 8191, 8959, 9717, 10452, 11157, 11822, 12440, 13007, 13516, 13965, 14354,
	14681, 14947, 15153, 15298, 15385, 15414, 15385, 15298, 15153, 14947, 14681, 14354, 13965, 13516, 13007,
	12440, 11822, 11157, 10452, 9717, 8959, 8191, 7422, 6664, 5927, 5219, 4550, 3926, 3351, 2830, 2364, 1952,
	1594, 1287, 1026, 809, 630, 485, 369, 277, 205, 150, 109, 78, 55, 38, 26, 18, 12, 8, 5, 3, 2, 1, 1, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

#endif
