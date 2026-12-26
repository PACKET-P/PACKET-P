// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// DAPNET's rubrics (pkt_rubric.h)
#include "pkt_rubric.h"

static uint8_t number(char c, bool lost, unsigned base)
{
	unsigned v = (uint8_t)c;
	return (lost && c == '?') || v <= base || v > base + PKT_RUBRIC_MAX ? 0u : (uint8_t)(v - base);
}

static char unshift(char c, bool lost)
{
	uint8_t v = (uint8_t)c;
	return lost && c == '?' ? '?' : v > 0x20u && v < 0x80u ? (char)(v - 1u) : ' ';
}

uint8_t pkt_rubric_name(const char *text, size_t len, bool lost, char name[PKT_RUBRIC_NAME_LEN + 1u])
{
	size_t n = 0;
	name[0] = 0;
	if (len < 3u || text[0] != '1') {
		return 0;
	}
	for (size_t i = 3; i < len && n < PKT_RUBRIC_NAME_LEN; i++) {
		char c = unshift(text[i], lost);
		if (n != 0 || c != ' ') {
			name[n++] = c;
		}
	}
	while (n != 0 && name[n - 1u] == ' ') {
		n--;
	}
	name[n] = 0;
	return number(text[1], lost, 0x1Fu);
}

uint8_t pkt_rubric_news(const char *text, size_t len, bool lost, uint8_t *item, char *out, size_t *n)
{
	if (len < 2u) {
		return 0;
	}
	uint8_t r = number(text[0], lost, 0x1Fu);
	*item = number(text[1], lost, 0x20u);
	if (r == 0 || *item == 0) {
		return 0;
	}
	*n = len - 2u;
	for (size_t i = 0; i < *n; i++) {
		out[i] = unshift(text[i + 2u], lost);
	}
	return r;
}

bool pkt_rubric_activation(uint32_t ric, uint8_t func, const char *text, size_t len)
{
	// The last character isn't checked: it has changed over the years
	static const uint8_t code[7] = { 50, 34, 53, 51, 51, 52, 52 };
	if (func != 2u || len != 8u) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(code); i++) {
		if ((uint8_t)text[i] != code[i] + (ric & 7u)) {
			return false;
		}
	}
	return true;
}
