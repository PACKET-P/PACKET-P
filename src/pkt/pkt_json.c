// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A small JSON reader and writer (pkt_json.h)
#include "pkt_json.h"

#include <string.h>

// ---- reading ----

static const char *ws(const char *p, const char *e)
{
	while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
		p++;
	return p;
}

static int hex(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static const char *skip_str(const char *p, const char *e)
{
	for (p++; p < e; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == '"')
			return p + 1;
		if (c < 0x20)
			return NULL;
		if (c == '\\') {
			if (++p >= e)
				return NULL;
			if (*p == 'u') {
				if (e - p < 5 || hex(p[1]) < 0 || hex(p[2]) < 0 || hex(p[3]) < 0 || hex(p[4]) < 0)
					return NULL;
				p += 4;
			} else if (!strchr("\"\\/bfnrt", *p)) {
				return NULL;
			}
		}
	}
	return NULL;
}

static const char *skip_num(const char *p, const char *e)
{
	const char *s = p;
	if (p < e && *p == '-')
		p++;
	if (p >= e || *p < '0' || *p > '9')
		return NULL;
	while (p < e && *p >= '0' && *p <= '9')
		p++;
	if (p < e && *p == '.') {
		const char *f = ++p;
		while (p < e && *p >= '0' && *p <= '9')
			p++;
		if (p == f)
			return NULL;
	}
	if (p < e && (*p == 'e' || *p == 'E')) {
		p++;
		if (p < e && (*p == '+' || *p == '-'))
			p++;
		const char *x = p;
		while (p < e && *p >= '0' && *p <= '9')
			p++;
		if (p == x)
			return NULL;
	}
	return p > s ? p : NULL;
}

// Past one value starting at p (no leading whitespace), checking it; NULL if malformed
static const char *skip(const char *p, const char *e, unsigned depth)
{
	if (p >= e)
		return NULL;
	switch (*p) {
	case '"':
		return skip_str(p, e);
	case '{':
	case '[': {
		bool obj = *p == '{';
		char close = obj ? '}' : ']';
		if (depth >= PJ_DEPTH_MAX)
			return NULL;
		p = ws(p + 1, e);
		if (p < e && *p == close)
			return p + 1;
		for (;;) {
			if (obj) {
				if (p >= e || *p != '"' || (p = skip_str(p, e)) == NULL)
					return NULL;
				p = ws(p, e);
				if (p >= e || *p != ':')
					return NULL;
				p = ws(p + 1, e);
			}
			if ((p = skip(p, e, depth + 1)) == NULL)
				return NULL;
			p = ws(p, e);
			if (p < e && *p == ',') {
				p = ws(p + 1, e);
				continue;
			}
			return p < e && *p == close ? p + 1 : NULL;
		}
	}
	case 't':
		return e - p >= 4 && memcmp(p, "true", 4) == 0 ? p + 4 : NULL;
	case 'f':
		return e - p >= 5 && memcmp(p, "false", 5) == 0 ? p + 5 : NULL;
	case 'n':
		return e - p >= 4 && memcmp(p, "null", 4) == 0 ? p + 4 : NULL;
	default:
		return skip_num(p, e);
	}
}

bool pj_doc(const char *s, size_t n, pj_val_t *root)
{
	const char *e = s + n, *p = ws(s, e), *q = skip(p, e, 0);
	if (q == NULL || ws(q, e) != e)
		return false;
	root->s = p;
	root->e = q;
	return true;
}

pj_type_t pj_type(pj_val_t v)
{
	if (v.s == NULL || v.s >= v.e)
		return PJ_NONE;
	switch (*v.s) {
	case '{': return PJ_OBJ;
	case '[': return PJ_ARR;
	case '"': return PJ_STR;
	case 't': return PJ_TRUE;
	case 'f': return PJ_FALSE;
	case 'n': return PJ_NULL;
	default: return PJ_NUM;
	}
}

// Members of a value pj_doc checked: no error paths below
void pj_iter(pj_val_t c, pj_iter_t *it)
{
	pj_type_t t = pj_type(c);
	it->obj = t == PJ_OBJ;
	if (t != PJ_OBJ && t != PJ_ARR) {
		it->p = it->e = c.s;
		return;
	}
	it->p = ws(c.s + 1, c.e);
	it->e = c.e - 1;	// the closing bracket
}

bool pj_next(pj_iter_t *it, pj_val_t *key, pj_val_t *val)
{
	if (it->p >= it->e)
		return false;
	const char *p = it->p;
	if (it->obj) {
		const char *k = p;
		p = skip_str(p, it->e);
		if (key != NULL) {
			key->s = k;
			key->e = p;
		}
		p = ws(ws(p, it->e) + 1, it->e);	// past the colon
	} else if (key != NULL) {
		key->s = key->e = NULL;
	}
	val->s = p;
	val->e = skip(p, it->e, 0);
	if (val->e == NULL)
		return false;
	p = ws(val->e, it->e);
	if (p < it->e && *p == ',')
		p = ws(p + 1, it->e);
	it->p = p;
	return true;
}

bool pj_get(pj_val_t obj, const char *key, pj_val_t *out)
{
	if (pj_type(obj) != PJ_OBJ)
		return false;
	size_t kl = strlen(key);
	pj_iter_t it;
	pj_val_t k, v;
	pj_iter(obj, &it);
	while (pj_next(&it, &k, &v)) {
		if ((size_t)(k.e - k.s) == kl + 2 && memcmp(k.s + 1, key, kl) == 0) {
			*out = v;
			return true;
		}
	}
	return false;
}

bool pj_i64(pj_val_t v, int64_t *out)
{
	pj_type_t t = pj_type(v);
	if (t == PJ_TRUE || t == PJ_FALSE) {
		*out = t == PJ_TRUE;
		return true;
	}
	if (t != PJ_NUM)
		return false;
	const char *p = v.s;
	bool neg = *p == '-';
	if (neg)
		p++;
	int64_t n = 0;
	for (; p < v.e && *p >= '0' && *p <= '9'; p++) {
		if (n > (INT64_MAX - 9) / 10)
			return false;
		n = n * 10 + (*p - '0');
	}
	if (p < v.e && *p == '.') {		// a float: whole only (WPS sends whole numbers, Python may add ".0")
		for (p++; p < v.e && *p == '0'; p++)
			;
		if (p < v.e && *p >= '1' && *p <= '9')
			return false;
	}
	if (p < v.e && (*p == 'e' || *p == 'E'))
		return false;
	*out = neg ? -n : n;
	return true;
}

bool pj_bool(pj_val_t v)
{
	int64_t n;
	return pj_i64(v, &n) && n != 0;
}

// One code point as UTF-8 into d (room for 4), its length
static size_t utf8(uint32_t c, char *d)
{
	if (c < 0x80) {
		d[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		d[0] = (char)(0xC0 | c >> 6);
		d[1] = (char)(0x80 | (c & 0x3F));
		return 2;
	}
	if (c < 0x10000) {
		d[0] = (char)(0xE0 | c >> 12);
		d[1] = (char)(0x80 | (c >> 6 & 0x3F));
		d[2] = (char)(0x80 | (c & 0x3F));
		return 3;
	}
	d[0] = (char)(0xF0 | c >> 18);
	d[1] = (char)(0x80 | (c >> 12 & 0x3F));
	d[2] = (char)(0x80 | (c >> 6 & 0x3F));
	d[3] = (char)(0x80 | (c & 0x3F));
	return 4;
}

static uint32_t hex4(const char *p)
{
	return (uint32_t)(hex(p[0]) << 12 | hex(p[1]) << 8 | hex(p[2]) << 4 | hex(p[3]));
}

int pj_str(pj_val_t v, char *dst, size_t cap)
{
	if (cap == 0)
		return -1;
	dst[0] = 0;
	if (pj_type(v) != PJ_STR)
		return -1;
	size_t n = 0;
	for (const char *p = v.s + 1; p < v.e - 1; p++) {
		char tmp[4];
		size_t k = 1;
		if (*p != '\\') {
			tmp[0] = *p;
			// A multi-byte character goes whole or not at all
			if (((unsigned char)*p & 0xC0) == 0xC0) {
				size_t len = ((unsigned char)*p & 0xE0) == 0xC0 ? 2 : ((unsigned char)*p & 0xF0) == 0xE0 ? 3 : 4;
				if (n + len >= cap)
					break;
			}
		} else {
			p++;
			switch (*p) {
			case 'b': tmp[0] = '\b'; break;
			case 'f': tmp[0] = '\f'; break;
			case 'n': tmp[0] = '\n'; break;
			case 'r': tmp[0] = '\r'; break;
			case 't': tmp[0] = '\t'; break;
			case 'u': {
				uint32_t c = hex4(p + 1);
				p += 4;
				if (c >= 0xD800 && c < 0xDC00 && v.e - 1 - p > 6 && p[1] == '\\' && p[2] == 'u') {
					uint32_t lo = hex4(p + 3);
					if (lo >= 0xDC00 && lo < 0xE000) {
						c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
						p += 6;
					}
				}
				if (c >= 0xD800 && c < 0xE000)
					c = 0xFFFD;	// a lone surrogate
				k = utf8(c, tmp);
				break;
			}
			default: tmp[0] = *p; break;	// " \ /
			}
		}
		if (n + k >= cap)
			break;
		memcpy(dst + n, tmp, k);
		n += k;
	}
	dst[n] = 0;
	return (int)n;
}

bool pj_streq(pj_val_t v, const char *lit)
{
	size_t n = strlen(lit);
	return pj_type(v) == PJ_STR && (size_t)(v.e - v.s) == n + 2 && memcmp(v.s + 1, lit, n) == 0;
}

int64_t pj_get_i64(pj_val_t obj, const char *key, int64_t def)
{
	pj_val_t v;
	int64_t n;
	return pj_get(obj, key, &v) && pj_i64(v, &n) ? n : def;
}

int pj_get_str(pj_val_t obj, const char *key, char *dst, size_t cap)
{
	pj_val_t v;
	if (cap != 0)
		dst[0] = 0;
	return pj_get(obj, key, &v) ? pj_str(v, dst, cap) : -1;
}

// ---- writing ----

void pjw_init(pjw_t *w, char *buf, size_t cap)
{
	memset(w, 0, sizeof(*w));
	w->b = buf;
	w->cap = cap;
	if (cap != 0)
		buf[0] = 0;
	else
		w->err = true;
}

static void put(pjw_t *w, const char *s, size_t n)
{
	if (w->err || w->n + n >= w->cap) {
		w->err = true;
		return;
	}
	memcpy(w->b + w->n, s, n);
	w->n += n;
	w->b[w->n] = 0;
}

// Before a value or a key: the comma between members
static void member(pjw_t *w)
{
	if (w->after_key) {
		w->after_key = false;
		return;
	}
	if (w->depth != 0 && (w->has & (1u << w->depth)))
		put(w, ",", 1);
	w->has |= 1u << w->depth;
}

static void open_c(pjw_t *w, char c)
{
	member(w);
	if (w->depth + 1u >= 32u) {
		w->err = true;
		return;
	}
	put(w, &c, 1);
	w->depth++;
	w->has &= ~(1u << w->depth);
	if (c == '[')
		w->arr |= 1u << w->depth;
	else
		w->arr &= ~(1u << w->depth);
}

void pjw_obj(pjw_t *w) { open_c(w, '{'); }
void pjw_arr(pjw_t *w) { open_c(w, '['); }

void pjw_end(pjw_t *w)
{
	if (w->depth == 0 || w->after_key) {
		w->err = true;
		return;
	}
	put(w, (w->arr & (1u << w->depth)) ? "]" : "}", 1);
	w->depth--;
}

static void put_esc(pjw_t *w, const char *s)
{
	static const char hx[] = "0123456789abcdef";
	put(w, "\"", 1);
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		uint32_t c = *p++;
		if (c >= 0x80) {		// UTF-8 to a code point; anything malformed is U+FFFD
			size_t more = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
			uint32_t min = more == 1 ? 0x80 : more == 2 ? 0x800 : 0x10000;
			c &= more == 1 ? 0x1F : more == 2 ? 0x0F : 0x07;
			bool bad = more == 0;
			for (size_t k = 0; k < more && !bad; k++) {
				if ((*p & 0xC0) != 0x80)
					bad = true;
				else
					c = c << 6 | (*p++ & 0x3Fu);
			}
			if (bad || c < min || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
				c = 0xFFFD;
		}
		char e[13];
		size_t n = 0;
		if (c == '"' || c == '\\') {
			e[n++] = '\\';
			e[n++] = (char)c;
		} else if (c == '\n') {
			e[n++] = '\\';
			e[n++] = 'n';
		} else if (c == '\r') {
			e[n++] = '\\';
			e[n++] = 'r';
		} else if (c == '\t') {
			e[n++] = '\\';
			e[n++] = 't';
		} else if (c >= 0x20 && c < 0x7F) {
			e[n++] = (char)c;
		} else {
			uint32_t u[2] = { c, 0 };
			size_t m = 1;
			if (c >= 0x10000) {
				u[0] = 0xD800 + ((c - 0x10000) >> 10);
				u[1] = 0xDC00 + ((c - 0x10000) & 0x3FF);
				m = 2;
			}
			for (size_t k = 0; k < m; k++) {
				e[n++] = '\\';
				e[n++] = 'u';
				e[n++] = hx[u[k] >> 12 & 15];
				e[n++] = hx[u[k] >> 8 & 15];
				e[n++] = hx[u[k] >> 4 & 15];
				e[n++] = hx[u[k] & 15];
			}
		}
		put(w, e, n);
	}
	put(w, "\"", 1);
}

void pjw_key(pjw_t *w, const char *key)
{
	member(w);
	put_esc(w, key);
	put(w, ":", 1);
	w->after_key = true;
}

void pjw_str(pjw_t *w, const char *utf8s)
{
	member(w);
	put_esc(w, utf8s);
}

void pjw_i64(pjw_t *w, int64_t v)
{
	char d[21];
	size_t n = sizeof d;
	uint64_t u = v < 0 ? 0u - (uint64_t)v : (uint64_t)v;
	do {
		d[--n] = (char)('0' + u % 10u);
		u /= 10u;
	} while (u != 0);
	if (v < 0)
		d[--n] = '-';
	member(w);
	put(w, d + n, sizeof d - n);
}

void pjw_bool(pjw_t *w, bool v)
{
	member(w);
	put(w, v ? "true" : "false", v ? 4 : 5);
}

size_t pjw_done(pjw_t *w)
{
	return w->err || w->depth != 0 || w->after_key ? 0 : w->n;
}
