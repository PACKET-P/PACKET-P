// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Emoji and emoticons (pkt_emoji.h)
#include "pkt_emoji.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Each emoticon, the emoji we send for it, then the others that read as it when they come in (0 ends a row)
typedef struct {
	const char *text;
	uint32_t send;
	uint32_t also[4];
} face_t;

static const face_t faces[] = {
	{ ":)", 0x1F642, { 0x1F60A, 0x263A, 0x1F60C } },	// slightly smiling; smiling eyes, white smiling, relieved
	{ ":D", 0x1F600, { 0x1F603, 0x1F604, 0x1F601 } },
	{ ":P", 0x1F61B, { 0x1F61C, 0x1F61D, 0x1F92A } },
	{ ":(", 0x1F641, { 0x2639, 0x1F61E, 0x1F61F } },
	{ ":O", 0x1F62E, { 0x1F632, 0x1F62F, 0x1F631 } },
	{ ";)", 0x1F609, { 0 } },
	{ ":'(", 0x1F622, { 0x1F62D } },
	{ ":|", 0x1F610, { 0x1F611 } },
	{ "XD", 0x1F606, { 0x1F602, 0x1F923 } },
	{ "<3", 0x2764, { 0x1F496, 0x1F495, 0x2665 } },
	{ "(y)", 0x1F44D, { 0 } },
};
#define FACES	(sizeof faces / sizeof faces[0])

// Typed alternatives that send the same emoji
static const struct { const char *typed; uint8_t face; } alias[] = { { ":p", 2 }, { ":o", 4 }, { ":-)", 0 },
								     { ":-D", 1 }, { ":-(", 3 }, { ";-)", 5 } };

// One UTF-8 character at s: its code point and length (a malformed byte: itself, length 1)
static uint32_t decode(const unsigned char *s, size_t *len)
{
	if (s[0] < 0x80) {
		*len = 1;
		return s[0];
	}
	size_t n = (s[0] & 0xE0) == 0xC0 ? 2 : (s[0] & 0xF0) == 0xE0 ? 3 : (s[0] & 0xF8) == 0xF0 ? 4 : 1;
	uint32_t c = n == 2 ? s[0] & 0x1Fu : n == 3 ? s[0] & 0x0Fu : n == 4 ? s[0] & 0x07u : s[0];
	for (size_t i = 1; i < n; i++) {
		if ((s[i] & 0xC0) != 0x80) {
			*len = 1;
			return s[0];
		}
		c = c << 6 | (s[i] & 0x3Fu);
	}
	*len = n;
	return c;
}

static size_t encode(uint32_t c, char *o)
{
	if (c < 0x80) {
		o[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		o[0] = (char)(0xC0 | c >> 6);
		o[1] = (char)(0x80 | (c & 0x3F));
		return 2;
	}
	if (c < 0x10000) {
		o[0] = (char)(0xE0 | c >> 12);
		o[1] = (char)(0x80 | (c >> 6 & 0x3F));
		o[2] = (char)(0x80 | (c & 0x3F));
		return 3;
	}
	o[0] = (char)(0xF0 | c >> 18);
	o[1] = (char)(0x80 | (c >> 12 & 0x3F));
	o[2] = (char)(0x80 | (c >> 6 & 0x3F));
	o[3] = (char)(0x80 | (c & 0x3F));
	return 4;
}

// Shapes one emoji and is nothing on its own: variation selectors, the joiner, skin tones, the keycap mark
static bool modifier(uint32_t c)
{
	return c == 0xFE0E || c == 0xFE0F || c == 0x200D || c == 0x20E3 || (c >= 0x1F3FB && c <= 0x1F3FF);
}

// A pictograph the font can't draw
static bool pictograph(uint32_t c)
{
	return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2B00 && c <= 0x2BFF) ||
	       (c >= 0x2300 && c <= 0x23FF);
}

typedef struct {
	char *o;
	size_t n, cap;
} out_t;

// Append len bytes, whole or not at all (so a character is never cut)
static bool put(out_t *w, const char *s, size_t len)
{
	if (w->n + len + 1 > w->cap)
		return false;
	memcpy(w->o + w->n, s, len);
	w->n += len;
	w->o[w->n] = 0;
	return true;
}

size_t pkt_emoji_to_text(const char *in, char *out, size_t cap)
{
	out_t w = { out, 0, cap };
	if (cap == 0)
		return 0;
	out[0] = 0;
	const unsigned char *s = (const unsigned char *)in;
	while (*s) {
		size_t len;
		uint32_t c = decode(s, &len);
		const char *text = NULL;
		if (modifier(c)) {
			s += len;
			continue;
		}
		for (size_t f = 0; f < FACES && text == NULL; f++) {
			if (faces[f].send == c)
				text = faces[f].text;
			for (size_t k = 0; k < 4 && faces[f].also[k] && text == NULL; k++)
				if (faces[f].also[k] == c)
					text = faces[f].text;
		}
		if (text == NULL && pictograph(c))
			text = ":?";
		bool ok = text != NULL ? put(&w, text, strlen(text)) : put(&w, (const char *)s, len);
		if (!ok)
			break;
		s += len;
	}
	return w.n;
}

static bool boundary_before(const char *in, const char *p)
{
	return p == in || p[-1] == ' ';
}

static bool boundary_after(char c)
{
	return c == 0 || c == ' ' || c == '.' || c == ',' || c == '!' || c == '?';
}

size_t pkt_emoji_from_text(const char *in, char *out, size_t cap)
{
	out_t w = { out, 0, cap };
	if (cap == 0)
		return 0;
	out[0] = 0;
	for (const char *p = in; *p;) {
		uint32_t emoji = 0;
		size_t used = 0;
		if (boundary_before(in, p)) {
			for (size_t f = 0; f < FACES && !emoji; f++) {
				size_t l = strlen(faces[f].text);
				if (strncmp(p, faces[f].text, l) == 0 && boundary_after(p[l])) {
					emoji = faces[f].send;
					used = l;
				}
			}
			for (size_t a = 0; a < sizeof alias / sizeof alias[0] && !emoji; a++) {
				size_t l = strlen(alias[a].typed);
				if (strncmp(p, alias[a].typed, l) == 0 && boundary_after(p[l])) {
					emoji = faces[alias[a].face].send;
					used = l;
				}
			}
		}
		if (emoji) {
			char e[8];
			size_t n = encode(emoji, e);
			if (emoji == 0x2764)
				n += encode(0xFE0F, e + n);	// the red heart, not the black one some fonts show
			if (!put(&w, e, n))
				break;
			p += used;
			continue;
		}
		size_t len;
		(void)decode((const unsigned char *)p, &len);
		if (!put(&w, p, len))
			break;
		p += len;
	}
	return w.n;
}
