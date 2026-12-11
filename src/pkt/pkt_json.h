// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A small JSON reader and writer for the WhatsPac client (pkt_wps.c; docs/WHATSPAC-PLAN.md). The reader works on the
// text in place, with no token table and no allocation: a value is a span of the text, and lookups walk it (the
// frames are a few KB at most). The writer builds ASCII-only JSON: anything past 0x7F goes as \uXXXX (a surrogate pair
// past U+FFFF), as Python's json.dumps does, so no multi-byte character is ever split between two link frames.
#ifndef PKT_JSON_H
#define PKT_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PJ_NONE, PJ_OBJ, PJ_ARR, PJ_STR, PJ_NUM, PJ_TRUE, PJ_FALSE, PJ_NULL } pj_type_t;

typedef struct {
	const char *s, *e;		// the value's text: s at its first character, e just past its last
} pj_val_t;

typedef struct {
	const char *p, *e;		// the next member, the container's end
	bool obj;
} pj_iter_t;

#define PJ_DEPTH_MAX	16u

// A whole document (one value, whitespace around it): false if it isn't valid JSON or nests past PJ_DEPTH_MAX
bool pj_doc(const char *s, size_t n, pj_val_t *root);
pj_type_t pj_type(pj_val_t v);
// An object's member by key (keys compared as written: WPS's are plain ASCII)
bool pj_get(pj_val_t obj, const char *key, pj_val_t *out);
// An object's or array's members in order; key is NULL for an array (or when not wanted)
void pj_iter(pj_val_t container, pj_iter_t *it);
bool pj_next(pj_iter_t *it, pj_val_t *key, pj_val_t *val);
// A whole number (an integer or a float with no fraction), or true / false as 1 / 0
bool pj_i64(pj_val_t v, int64_t *out);
bool pj_bool(pj_val_t v);	// true, or a non-zero number
// A string, its escapes undone (\uXXXX to UTF-8), into dst (always NUL-terminated, cut at a character boundary);
// the length written, or -1 when v isn't a string
int pj_str(pj_val_t v, char *dst, size_t cap);
bool pj_streq(pj_val_t v, const char *lit);	// a string equal to lit (no escapes in it)
// Convenience: a member as a number / string, def when missing or of another type
int64_t pj_get_i64(pj_val_t obj, const char *key, int64_t def);
int pj_get_str(pj_val_t obj, const char *key, char *dst, size_t cap);	// -1 (dst "") when missing

// The writer. Calls after an overflow do nothing; pjw_done says whether it all fitted
typedef struct {
	char *b;
	size_t cap, n;
	bool err, after_key;
	uint8_t depth;
	uint32_t has;			// bit d: the container at depth d has a member already
	uint32_t arr;			// bit d: the container at depth d is an array
} pjw_t;

void pjw_init(pjw_t *w, char *buf, size_t cap);
void pjw_obj(pjw_t *w);
void pjw_arr(pjw_t *w);
void pjw_end(pjw_t *w);			// closes the innermost object or array
void pjw_key(pjw_t *w, const char *key);
void pjw_str(pjw_t *w, const char *utf8);	// escaped, ASCII only (invalid UTF-8 as U+FFFD)
void pjw_i64(pjw_t *w, int64_t v);
void pjw_bool(pjw_t *w, bool v);
// The length (NUL-terminated in buf), 0 if it overflowed or a container is still open
size_t pjw_done(pjw_t *w);

#ifdef __cplusplus
}
#endif

#endif
