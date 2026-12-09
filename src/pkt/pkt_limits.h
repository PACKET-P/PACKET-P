// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Frame size limits shared by the packet modems (pkt_air, pkt_il2p_rx) and anything that embeds them: kept apart
// from pkt_air.h so a build without RadioFoundry's air interface (the MMDVM_HS hat firmware) can use the bit modems.
#ifndef PKT_LIMITS_H
#define PKT_LIMITS_H

#include "il2p.h"

#ifdef __cplusplus
extern "C" {
#endif

// The longest AX.25 frame either direction (no FCS): what RadioFoundry's APRS stack and KISS port carry with room
// to spare; the IL2P limit is 1023 + 16
#ifndef PKT_AX25_MAX
#define PKT_AX25_MAX		400u
#endif
#define PKT_IL2P_ENC_MAX	(IL2P_HDR_ENC + PKT_AX25_MAX + 2u * 16u + IL2P_CRC_BYTES)	// two blocks at most

#ifdef __cplusplus
}
#endif

#endif
