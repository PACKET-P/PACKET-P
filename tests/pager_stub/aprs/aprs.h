// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// For test_pager.c: the little pkt_pager.c needs of the firmware
#ifndef STUB_APRS_H
#define STUB_APRS_H
#include <stdint.h>
enum { APRS_MODE_OFF, APRS_MODE_HOLD };
typedef struct { uint8_t mode; } aprs_cfg_t;
void aprs_get_cfg(aprs_cfg_t *c);
void aprs_set_cfg(const aprs_cfg_t *c, uint32_t now_ms);
#endif
