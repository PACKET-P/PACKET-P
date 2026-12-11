// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Emoji and emoticons for the WhatsPac client (docs/WHATSPAC-PLAN.md): the radio's font has no emoji, so a handful
// become text emoticons as messages come in (:) :D :P :( :O ;) :'( :| XD <3 (y)), any other emoji ":?", and the
// modifiers that only shape one (variation selectors, skin tones, joiners) go. Going out, those emoticons typed on
// their own (after a space or the start, before a space, . , ! ? or the end) become the emoji, so the people on WPS's
// web and app clients see them as they meant. UTF-8 both ways; portable.
#ifndef PKT_EMOJI_H
#define PKT_EMOJI_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// in as the radio shows it, into out (cap bytes, NUL-terminated, cut at a character); the length written
size_t pkt_emoji_to_text(const char *in, char *out, size_t cap);
// in as typed, with its emoticons as emoji, into out (the same)
size_t pkt_emoji_from_text(const char *in, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
