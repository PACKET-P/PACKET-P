// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// DAPNET's rubrics: numbered news channels (1 to 95) sent to every pager on two addresses, both as text (function 3).
// One is added to every character of a name or of news:
//   names, RIC 4512:  '1', rubric + 0x1F, '*', name
//   news,  RIC 4520:  rubric + 0x1F, item number + 0x20, text
// A rubric's news is numbered items (DAPNET sends 1 to 10): a new text takes the place of the item's last one.
// Portable, host tested (tests/test_pager.c)
#ifndef PKT_RUBRIC_H
#define PKT_RUBRIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PKT_RUBRIC_NAME_RIC	4512u
#define PKT_RUBRIC_NEWS_RIC	4520u
#define PKT_RUBRIC_FUNC		3u
#define PKT_RUBRIC_MAX		95u
#define PKT_RUBRIC_NAME_LEN	16u

// The page's text as its rubric's number (1 to 95), 0 when it isn't one. lost: characters of the page read '?' for lost
// ones: they stay '?', and a number among them is refused
// A name, cut to PKT_RUBRIC_NAME_LEN and without the spaces around it
uint8_t pkt_rubric_name(const char *text, size_t len, bool lost, char name[PKT_RUBRIC_NAME_LEN + 1u]);
// News: *item its number, out (len characters at most, no terminator) its text, *n how long
uint8_t pkt_rubric_news(const char *text, size_t len, bool lost, uint8_t *item, char *out, size_t *n);
// DAPNET's activation call for Skyper pagers: function 2 to the pager's own address, 8 characters made from the address.
// Nothing to read, and nothing to activate here
bool pkt_rubric_activation(uint32_t ric, uint8_t func, const char *text, size_t len);

#endif
