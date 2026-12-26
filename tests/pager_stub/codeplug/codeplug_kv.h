// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// For test_pager.c: the little pkt_pager.c needs of the firmware
#include <stdbool.h>
#include <stdint.h>
#define CODEPLUG_KEY_PAGER_RUBRIC	0x7040u
typedef struct { uint16_t lo, hi; } codeplug_kv_cursor_t;
void codeplug_kv_begin(codeplug_kv_cursor_t *c, uint16_t lo, uint16_t hi);
int codeplug_kv_next(codeplug_kv_cursor_t *c, uint16_t *key, void *buf, uint16_t max);
bool codeplug_kv_set(uint16_t key, const void *value, uint16_t len);
bool codeplug_kv_remove(uint16_t key);
uint8_t codeplug_kv_serial(void);
