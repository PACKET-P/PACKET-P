// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Emoji and emoticons (src/pkt/pkt_emoji.c): incoming emoji as the radio shows them, typed emoticons as the emoji sent.
#include <stdio.h>
#include <string.h>

#include "pkt_emoji.h"

static int checks, fails;

static void to_text(const char *in, const char *want)
{
	char out[128];
	pkt_emoji_to_text(in, out, sizeof out);
	checks++;
	if (strcmp(out, want) != 0) {
		fails++;
		printf("FAIL to_text \"%s\": got \"%s\", want \"%s\"\n", in, out, want);
	}
}

static void from_text(const char *in, const char *want)
{
	char out[128];
	pkt_emoji_from_text(in, out, sizeof out);
	checks++;
	if (strcmp(out, want) != 0) {
		fails++;
		printf("FAIL from_text \"%s\": got \"%s\", want \"%s\"\n", in, out, want);
	}
}

#define SMILE	"\xF0\x9F\x99\x82"	// U+1F642 slightly smiling face
#define GRIN	"\xF0\x9F\x98\x80"	// U+1F600
#define TONGUE	"\xF0\x9F\x98\x9B"	// U+1F61B
#define FROWN	"\xF0\x9F\x99\x81"	// U+1F641
#define WOW	"\xF0\x9F\x98\xAE"	// U+1F62E
#define WINK	"\xF0\x9F\x98\x89"	// U+1F609
#define CRY	"\xF0\x9F\x98\xA2"	// U+1F622
#define HEART	"\xE2\x9D\xA4\xEF\xB8\x8F"	// U+2764 U+FE0F
#define THUMB	"\xF0\x9F\x91\x8D"	// U+1F44D

int main(void)
{
	// In: each face, its relatives, the modifiers dropped, other pictographs ":?", text and accents untouched
	to_text("Hi " SMILE, "Hi :)");
	to_text(GRIN " " TONGUE " " FROWN " " WOW " " WINK " " CRY, ":D :P :( :O ;) :'(");
	to_text("\xF0\x9F\x98\x8A \xE2\x98\xBA\xEF\xB8\x8F \xF0\x9F\x98\x84 \xF0\x9F\x98\xAD", ":) :) :D :'(");	// 1F60A, 263A FE0F, 1F604, 1F62D
	to_text(HEART " " THUMB " \xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD", "<3 (y) (y)");	// a thumb with a skin tone
	to_text("\xF0\x9F\x98\x82 \xF0\x9F\x98\x90", "XD :|");	// 1F602, 1F610
	to_text("Caf\xC3\xA9 \xE2\x98\x95 at 7 \xF0\x9F\x93\xBB", "Caf\xC3\xA9 :? at 7 :?");	// coffee, radio
	to_text("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x92\xBB", ":?:?");	// man ZWJ laptop: the joiner goes
	to_text("plain text, no emoji", "plain text, no emoji");
	char small[6];
	pkt_emoji_to_text("ab" SMILE SMILE "cd", small, sizeof small);
	checks++;
	if (strcmp(small, "ab:)") != 0) {	// cut where the next face doesn't fit whole
		fails++;
		printf("FAIL cut: \"%s\"\n", small);
	}

	// Out: each emoticon on its own, the aliases, punctuation after; not inside words or URLs
	from_text(":)", SMILE);
	from_text("Hi :) see you :D", "Hi " SMILE " see you " GRIN);
	from_text(":P :p :( :O :o ;) :'( <3 (y)", TONGUE " " TONGUE " " FROWN " " WOW " " WOW " " WINK " " CRY " " HEART " " THUMB);
	from_text(":-) :-D :-( ;-)", SMILE " " GRIN " " FROWN " " WINK);
	from_text("Great :), thanks!", "Great " SMILE ", thanks!");
	from_text("XD that was funny", "\xF0\x9F\x98\x86 that was funny");
	from_text("http://example.com x:Dy a:)b (see :))", "http://example.com x:Dy a:)b (see :))");
	from_text("Caf\xC3\xA9 :)", "Caf\xC3\xA9 " SMILE);
	// A round trip: what we send reads back as typed
	char sent[128], back[128];
	pkt_emoji_from_text("Morning :) all <3", sent, sizeof sent);
	pkt_emoji_to_text(sent, back, sizeof back);
	checks++;
	if (strcmp(back, "Morning :) all <3") != 0) {
		fails++;
		printf("FAIL round trip: \"%s\"\n", back);
	}

	printf("test_emoji: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
