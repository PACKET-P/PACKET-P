// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// For test_pager.c: the little pkt_pager.c needs of the firmware
#include <stddef.h>
#include <stdint.h>
typedef struct {
	uint32_t pager_hz, pager_ric[4];
	uint8_t pager_flags, pager_rubrics[12];
} settings_t;
uint32_t settings_read_field(size_t offset, size_t size);
void settings_read_part(void *out, size_t offset, size_t size);
#define SETTINGS_FIELD(f)	settings_read_field(offsetof(settings_t, f), sizeof(((settings_t *)0)->f))
settings_t *settings_begin(void);
void settings_end(uint32_t now_ms);
