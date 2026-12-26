// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The pager's settings and pages (pkt_pager.h)
#include "config.h"
#if CONFIG_PAGER	// the whole file
#include "pkt/pkt_pager.h"

#include <string.h>

#include "aprs/aprs.h"
#include "aprs/aprs_int.h"	// the engine's lock: the pager's few words are held as shortly as its own
#include "codeplug/codeplug_kv.h"
#include "hal_time.h"
#include "settings/settings.h"

// A page in the pool: this, then len characters
typedef struct {
	uint32_t ric, ms;
	uint8_t func, kind, lost, len;
	uint8_t flags;
} rec_t;
#define F_OURS		0x01u
#define F_UNREAD	0x02u
#define REC		sizeof(rec_t)
#define NEWS		0x200000u	// news is kept under this + its rubric for an address: above every real one

static struct {
	pkt_pager_cfg_t cfg;
	pkt_pager_view_t v;
	uint16_t used;
	uint8_t total;			// records in the pool: pages and news
	uint8_t nknown;
	struct {
		uint8_t num;
		uint8_t saved;		// NAME_*: its key in flash
		char name[PKT_RUBRIC_NAME_LEN + 1u];	// as sent, the German letters too
	} known[PKT_PAGER_KNOWN];	// by number
	bool ready;			// the settings are read: which rubrics are followed is known
	uint8_t pool[PKT_PAGER_POOL];
} pg;
enum { NAME_NONE, NAME_SAVED, NAME_OLD };	// no key, the name's, another name's
#define NAME_SAVE_MS	3000u		// names saved this long after the first change: several at once wait together
#define NAME_RETRY_MS	60000u		// ... and after a write refused (a CPS session)
_Static_assert(PKT_PAGER_KNOWN < PKT_RUBRIC_MAX, "the list can fill up: pkt_pager_follow says so");
// The radio task's alone
static pkt_pocsag_rx_t rx;
static uint16_t rx_baud;
static uint32_t rx_now;

static bool followed(const pkt_pager_cfg_t *c, uint8_t num)
{
	return (c->follow[num / 8u] >> (num % 8u) & 1u) != 0;
}

// --- The rubrics known (lock held) ---

static int known_at(uint8_t num)
{
	for (uint8_t i = 0; i < pg.nknown; i++) {
		if (pg.known[i].num == num) {
			return i;
		}
	}
	return -1;
}

// Its place in the list, added when new; the list full, in place of one neither followed nor with a key still to remove. -1: none is
static int know(uint8_t num)
{
	int at = known_at(num);
	if (at >= 0) {
		return at;
	}
	if (pg.nknown == PKT_PAGER_KNOWN) {
		uint8_t k = 0;
		while (k < pg.nknown && (followed(&pg.cfg, pg.known[k].num) || pg.known[k].saved != NAME_NONE)) {
			k++;
		}
		if (k == pg.nknown) {
			return -1;
		}
		pg.nknown--;
		memmove(&pg.known[k], &pg.known[k + 1u], (size_t)(pg.nknown - k) * sizeof(pg.known[0]));
	}
	at = 0;
	while (at < pg.nknown && pg.known[at].num < num) {
		at++;
	}
	memmove(&pg.known[at + 1], &pg.known[at], (size_t)(pg.nknown - at) * sizeof(pg.known[0]));
	pg.nknown++;
	pg.known[at].num = num;
	pg.known[at].name[0] = 0;
	pg.known[at].saved = NAME_NONE;
	pg.v.news_serial++;
	return at;
}

static void tidy(void);

// The settings changed: the followed rubrics are listed, and news no longer wanted goes
static void cfg_use(const pkt_pager_cfg_t *c)
{
	LOCK();
	pg.cfg = *c;
	for (uint8_t n = 1; n <= PKT_RUBRIC_MAX; n++) {
		if (followed(c, n)) {
			(void)know(n);
		}
	}
	tidy();
	pg.v.news_serial++;
	UNLOCK();
}

// --- Settings ---

void pkt_pager_cfg_default(pkt_pager_cfg_t *c)
{
	memset(c, 0, sizeof(*c));
	c->hz = PKT_PAGER_FREQ_DEFAULT;
	c->baud = 1200;
}

bool pkt_pager_cfg_ok(const pkt_pager_cfg_t *c)
{
	for (unsigned i = 0; i < PKT_PAGER_RICS; i++) {
		if (c->ric[i] > PKT_POCSAG_RIC_MAX) {
			return false;
		}
	}
	unsigned n = 0;
	for (uint8_t i = 1; i <= PKT_RUBRIC_MAX; i++) {
		n += followed(c, i);
	}
	return n <= PKT_PAGER_KNOWN && c->mode < PKT_PAGER_MODES && pkt_pocsag_baud_ok(c->baud) && c->hz != 0;
}

void pkt_pager_init(void)
{
	static const uint16_t bauds[] = { 1200, 512, 2400, 1200 };	// 0, an older record's, is the usual one
	pkt_pager_cfg_t c;
	pkt_pager_cfg_default(&c);
	uint32_t hz = SETTINGS_FIELD(pager_hz);
	uint8_t f = SETTINGS_FIELD(pager_flags);
	c.hz = hz != 0 ? hz : c.hz;
	for (unsigned i = 0; i < PKT_PAGER_RICS; i++) {
		c.ric[i] = settings_read_field(offsetof(settings_t, pager_ric) + i * sizeof(uint32_t), sizeof(uint32_t));
	}
	c.mode = f & 3u;
	c.baud = bauds[(f >> 2) & 3u];
	c.all = (f & 0x10u) != 0;
	c.rubrics = (f & 0x20u) != 0;
	c.german = (f & 0x40u) != 0;
	settings_read_part(c.follow, offsetof(settings_t, pager_rubrics), sizeof(c.follow));
	if (!pkt_pager_cfg_ok(&c)) {
		pkt_pager_cfg_default(&c);
	}
	cfg_use(&c);
	pg.ready = true;
}

void pkt_pager_get_cfg(pkt_pager_cfg_t *c)
{
	LOCK();
	*c = pg.cfg;
	UNLOCK();
}

bool pkt_pager_set_cfg(const pkt_pager_cfg_t *c)
{
	if (!pkt_pager_cfg_ok(c)) {
		return false;
	}
	pkt_pager_cfg_t n = *c;
	if (n.mode != PKT_PAGER_OFF) {
		// One receiver: this mode takes over from APRS mode (aprs_set_cfg does the same the other way)
		static aprs_cfg_t a;	// off the UI task's stack; written by whoever changes the settings, one at a time
		aprs_get_cfg(&a);
		if (a.mode != APRS_MODE_OFF) {
			a.mode = APRS_MODE_OFF;
			aprs_set_cfg(&a, hal_millis());
		}
	}
	settings_t *s = settings_begin();
	s->pager_hz = n.hz;
	memcpy(s->pager_ric, n.ric, sizeof(s->pager_ric));
	s->pager_flags = (uint8_t)(n.mode | (n.baud == 512u ? 4u : n.baud == 2400u ? 8u : 0u) | (n.all ? 0x10u : 0u) |
				   (n.rubrics ? 0x20u : 0u) | (n.german ? 0x40u : 0u));
	memcpy(s->pager_rubrics, n.follow, sizeof(s->pager_rubrics));
	settings_end(hal_millis());
	cfg_use(&n);
	return true;
}

void pkt_pager_yield(void)
{
	pkt_pager_cfg_t c;
	pkt_pager_get_cfg(&c);
	if (c.mode != PKT_PAGER_OFF) {
		c.mode = PKT_PAGER_OFF;
		(void)pkt_pager_set_cfg(&c);
	}
}

// --- The followed rubrics' names in flash: one key each, as sent ---

// What the keys say, at start and when something else changed them (a codeplug written)
static void names_load(void)
{
	LOCK();
	for (uint8_t i = 0; i < pg.nknown; i++) {
		pg.known[i].saved = NAME_NONE;
	}
	UNLOCK();
	codeplug_kv_cursor_t c;
	codeplug_kv_begin(&c, CODEPLUG_KEY_PAGER_RUBRIC + 1u, CODEPLUG_KEY_PAGER_RUBRIC + PKT_RUBRIC_MAX);
	uint16_t key;
	char name[PKT_RUBRIC_NAME_LEN + 1u];
	int len;
	while ((len = codeplug_kv_next(&c, &key, name, PKT_RUBRIC_NAME_LEN)) >= 0) {
		bool ok = len > 0 && len <= (int)PKT_RUBRIC_NAME_LEN;
		for (int i = 0; ok && i < len; i++) {
			ok = name[i] >= 0x20 && name[i] < 0x7F;
		}
		name[ok ? len : 0] = 0;
		uint8_t num = (uint8_t)(key - CODEPLUG_KEY_PAGER_RUBRIC);
		LOCK();
		int at = known_at(num);
		if (at < 0) {
			at = know(num);		// not followed: listed until its key is removed
		}
		if (at >= 0) {
			if (ok && pg.known[at].name[0] == 0) {	// a name heard since the start is newer
				strcpy(pg.known[at].name, name);
				pg.v.news_serial++;
			}
			pg.known[at].saved = ok && strcmp(pg.known[at].name, name) == 0 ? NAME_SAVED : NAME_OLD;
		}
		UNLOCK();
	}
}

void pkt_pager_poll(uint32_t now_ms)
{
	static bool loaded, waiting;
	static uint8_t seen;
	static uint32_t since, wait;
	if (!pg.ready) {
		return;
	}
	uint8_t serial = codeplug_kv_serial();
	if (!loaded || serial != seen) {
		names_load();
		loaded = true;
		seen = serial;
	}
	uint8_t num = 0;
	bool keep = false;
	char name[PKT_RUBRIC_NAME_LEN + 1u];
	LOCK();
	for (uint8_t i = 0; i < pg.nknown && num == 0; i++) {
		keep = followed(&pg.cfg, pg.known[i].num) && pg.known[i].name[0] != 0;
		if (keep ? pg.known[i].saved != NAME_SAVED : pg.known[i].saved != NAME_NONE && !followed(&pg.cfg, pg.known[i].num)) {
			num = pg.known[i].num;
			strcpy(name, pg.known[i].name);
		}
	}
	UNLOCK();
	if (num == 0) {
		waiting = false;
		return;
	}
	if (!waiting) {
		waiting = true;
		since = now_ms;
		wait = NAME_SAVE_MS;
	}
	if (now_ms - since < wait) {
		return;
	}
	uint16_t key = (uint16_t)(CODEPLUG_KEY_PAGER_RUBRIC + num);
	if (!(keep ? codeplug_kv_set(key, name, (uint16_t)strlen(name)) : codeplug_kv_remove(key))) {
		since = now_ms;
		wait = NAME_RETRY_MS;
		return;
	}
	wait = 0;	// the others follow at once
	if (codeplug_kv_serial() == (uint8_t)(serial + 1u)) {
		seen = (uint8_t)(serial + 1u);	// this write alone: nothing to read again
	}
	LOCK();
	int at = known_at(num);
	if (at >= 0) {
		pg.known[at].saved = !keep ? NAME_NONE : strcmp(pg.known[at].name, name) == 0 ? NAME_SAVED : NAME_OLD;
	}
	UNLOCK();
}

// A character as shown (lock held): the seven that German networks send their letters as (DIN 66003), in Latin-1
static char shown(char c)
{
	static const char ascii[] = "[\\]{|}~";
	static const uint8_t german[] = { 0xC4, 0xD6, 0xDC, 0xE4, 0xF6, 0xFC, 0xDF };
	const char *p = pg.cfg.german && c != 0 ? strchr(ascii, c) : NULL;
	return p != NULL ? (char)german[p - ascii] : c == 0x7F ? ' ' : c;	// no glyph for 0x7F
}

// --- The pages kept ---

static rec_t rec_at(uint16_t at)
{
	rec_t r;
	memcpy(&r, &pg.pool[at], REC);	// records lie at any address
	return r;
}

static uint16_t rec_next(uint16_t at)
{
	return (uint16_t)(at + REC + rec_at(at).len);
}

static bool is_news(uint32_t ric) { return ric >= NEWS; }

// Where record i from the newest of a kind starts (lock held): news of rubric num, or 0, the pages. -1: no more
static int rec_find(uint8_t num, uint8_t i)
{
	unsigned n = 0;
	uint16_t at = 0;
	for (uint8_t k = 0; k < pg.total; k++, at = rec_next(at)) {
		uint32_t ric = rec_at(at).ric;
		n += num != 0 ? ric == NEWS + num : !is_news(ric);
	}
	if (i >= n) {
		return -1;
	}
	for (at = 0, n -= i;; at = rec_next(at)) {
		uint32_t ric = rec_at(at).ric;
		if ((num != 0 ? ric == NEWS + num : !is_news(ric)) && --n == 0) {
			return at;
		}
	}
}

static void rec_drop(uint16_t at)
{
	rec_t r = rec_at(at);
	uint16_t n = (uint16_t)(REC + r.len);
	uint8_t un = (r.flags & F_UNREAD) != 0;
	memmove(&pg.pool[at], &pg.pool[at + n], (size_t)(pg.used - at - n));
	pg.used = (uint16_t)(pg.used - n);
	pg.total--;
	if (is_news(r.ric)) {
		pg.v.news--;
		pg.v.news_unread = (uint8_t)(pg.v.news_unread - un);
		pg.v.news_serial++;
	} else {
		pg.v.count--;
		pg.v.unread = (uint8_t)(pg.v.unread - un);
	}
}

// News of rubrics not followed, or all of it with rubrics off (lock held)
static void tidy(void)
{
	uint16_t at = 0;
	for (uint8_t k = pg.total; k > 0; k--) {
		uint32_t ric = rec_at(at).ric;
		if (is_news(ric) && (!pg.cfg.rubrics || !followed(&pg.cfg, (uint8_t)(ric - NEWS)))) {
			rec_drop(at);
		} else {
			at = rec_next(at);
		}
	}
}

// Room for a record of len characters, the oldest news going first: news never costs a page its place. False: no room
static bool make_room(uint8_t len, bool news)
{
	while (pg.used + REC + len > PKT_PAGER_POOL || pg.total == 0xFFu) {
		uint16_t at = 0;
		uint8_t k = 0;
		while (k < pg.total && !is_news(rec_at(at).ric)) {
			at = rec_next(at);
			k++;
		}
		if (k == pg.total) {
			if (news) {
				return false;
			}
			at = 0;
		}
		rec_drop(at);
	}
	return true;
}

static void rec_add(const rec_t *r, const char *text)
{
	memcpy(&pg.pool[pg.used], r, REC);
	memcpy(&pg.pool[pg.used + REC], text, r->len);
	pg.used = (uint16_t)(pg.used + REC + r->len);
	pg.total++;
	if (is_news(r->ric)) {
		pg.v.news++;
		pg.v.news_unread++;
		pg.v.news_serial++;
	} else {
		pg.v.count++;
		pg.v.unread++;
		pg.v.serial++;
	}
}

// The same text but for the characters lost in either
static bool same_text(const char *a, bool a_lost, const char *b, bool b_lost, uint8_t len)
{
	for (uint8_t i = 0; i < len; i++) {
		if (a[i] != b[i] && !(a_lost && a[i] == '?') && !(b_lost && b[i] == '?')) {
			return false;
		}
	}
	return true;
}

// A rubric's news (lock held): kept when it is followed, in place of the item's last text. The network sends each item
// again and again: the same text changes nothing, but for a better copy of one received with losses
static void on_news(uint8_t num, uint8_t item, const char *text, uint8_t len, uint8_t lost)
{
	(void)know(num);
	if (!followed(&pg.cfg, num)) {
		return;
	}
	uint16_t at = 0;
	for (uint8_t k = 0; k < pg.total; k++, at = rec_next(at)) {
		rec_t r = rec_at(at);
		if (r.ric != NEWS + num || r.func != item) {
			continue;
		}
		char *old = (char *)&pg.pool[at + REC];
		if (r.len == len && same_text(old, r.lost != 0, text, lost != 0, len)) {
			if (lost < r.lost) {
				r.lost = lost;
				memcpy(&pg.pool[at], &r, REC);
				memcpy(old, text, len);
				pg.v.news_serial++;
			}
			pg.v.repeats++;
			return;
		}
		rec_drop(at);
		break;
	}
	if (make_room(len, true)) {
		rec_t r = { .ric = NEWS + num, .ms = rx_now, .func = item, .kind = PKT_POCSAG_ALPHA, .lost = lost, .len = len,
			    .flags = F_UNREAD };
		rec_add(&r, text);
	}
}

// A page of the rubrics' (lock held): taken, whether or not it is kept
static bool rubric_page(const pkt_pocsag_page_t *p)
{
	static char t[PKT_POCSAG_TEXT_MAX];	// the radio task's alone
	if (!pg.cfg.rubrics || p->func != PKT_RUBRIC_FUNC) {
		return false;
	}
	if (p->ric == PKT_RUBRIC_NAME_RIC) {
		char name[PKT_RUBRIC_NAME_LEN + 1u];
		uint8_t num = pkt_rubric_name(p->text, p->len, p->lost != 0, name);
		int at = num != 0 ? know(num) : -1;
		// A name with characters lost only where there is none yet
		if (at >= 0 && name[0] != 0 && strcmp(pg.known[at].name, name) != 0 &&
		    (p->lost == 0 || pg.known[at].name[0] == 0)) {
			strcpy(pg.known[at].name, name);
			pg.known[at].saved = pg.known[at].saved != NAME_NONE ? NAME_OLD : NAME_NONE;
			pg.v.news_serial++;
		}
		return true;
	}
	if (p->ric == PKT_RUBRIC_NEWS_RIC) {
		uint8_t item;
		size_t n;
		uint8_t num = pkt_rubric_news(p->text, p->len, p->lost != 0, &item, t, &n);
		if (num != 0) {
			on_news(num, item, t, (uint8_t)n, p->lost);
		}
		return true;
	}
	return false;
}

static bool repeated(const pkt_pocsag_page_t *p, uint32_t now_ms)
{
	uint16_t at = 0;
	for (uint8_t i = 0; i < pg.total; i++) {
		rec_t r = rec_at(at);
		if (r.ric == p->ric && r.func == p->func && r.len == p->len && now_ms - r.ms < PKT_PAGER_REPEAT_MS &&
		    memcmp(&pg.pool[at + REC], p->text, r.len) == 0) {
			return true;
		}
		at = (uint16_t)(at + REC + r.len);
	}
	return false;
}

static void on_page(void *ctx, const pkt_pocsag_page_t *p)
{
	(void)ctx;
	bool ours = false, any = false;
	LOCK();
	pg.v.heard++;
	if (rubric_page(p)) {
		UNLOCK();
		return;
	}
	for (unsigned i = 0; i < PKT_PAGER_RICS; i++) {
		any = any || pg.cfg.ric[i] != 0;
		ours = ours || (pg.cfg.ric[i] != 0 && pg.cfg.ric[i] == p->ric);
	}
	ours = ours || !any;	// no RIC set yet: every page counts as ours
	if (pg.cfg.rubrics && any && ours && pkt_rubric_activation(p->ric, p->func, p->text, p->len)) {
		// nothing to read
	} else if (!ours && !pg.cfg.all) {
		pg.v.others++;
	} else if (repeated(p, rx_now)) {
		pg.v.repeats++;
	} else {
		(void)make_room(p->len, false);
		rec_t r = { .ric = p->ric, .ms = rx_now, .func = p->func, .kind = p->kind, .lost = p->lost, .len = p->len,
			    .flags = (uint8_t)(F_UNREAD | (ours ? F_OURS : 0u)) };
		rec_add(&r, p->text);
	}
	UNLOCK();
}

void pkt_pager_view(pkt_pager_view_t *v)
{
	LOCK();
	*v = pg.v;
	UNLOCK();
}

static bool get(uint8_t num, uint8_t i, pkt_pager_page_t *out, bool read)
{
	LOCK();
	int at = rec_find(num, i);
	if (at >= 0) {
		rec_t r = rec_at((uint16_t)at);
		out->ric = r.ric;
		out->rubric = num;
		out->ms = r.ms;
		out->func = r.func;
		out->kind = r.kind;
		out->lost = r.lost;
		out->ours = (r.flags & F_OURS) != 0;
		out->unread = (r.flags & F_UNREAD) != 0;
		for (size_t k = 0; k < r.len; k++) {
			out->text[k] = shown((char)pg.pool[(size_t)at + REC + k]);
		}
		out->text[r.len] = 0;
		if (read && out->unread) {
			r.flags &= (uint8_t)~F_UNREAD;
			memcpy(&pg.pool[at], &r, REC);
			if (num != 0) {
				pg.v.news_unread--;
			} else {
				pg.v.unread--;
			}
		}
	}
	UNLOCK();
	return at >= 0;
}

bool pkt_pager_get(uint8_t i, pkt_pager_page_t *out, bool read) { return get(0, i, out, read); }

bool pkt_pager_news(uint8_t num, uint8_t i, pkt_pager_page_t *out, bool read)
{
	return num != 0 && get(num, i, out, read);
}

bool pkt_pager_delete(uint8_t i)
{
	LOCK();
	int at = rec_find(0, i);
	if (at >= 0) {
		rec_drop((uint16_t)at);
	}
	UNLOCK();
	return at >= 0;
}

void pkt_pager_clear(void)
{
	LOCK();
	pg.used = 0;
	pg.total = pg.v.count = pg.v.unread = pg.v.news = pg.v.news_unread = 0;
	pg.v.news_serial++;
	UNLOCK();
}

// --- The rubrics ---

static void rubric_out(uint8_t k, pkt_pager_rubric_t *out)
{
	out->num = pg.known[k].num;
	out->followed = followed(&pg.cfg, out->num);
	size_t n = strlen(pg.known[k].name);
	for (size_t i = 0; i < n; i++) {
		out->name[i] = shown(pg.known[k].name[i]);
	}
	out->name[n] = 0;
	out->count = out->unread = 0;
	uint16_t at = 0;
	for (uint8_t i = 0; i < pg.total; i++, at = rec_next(at)) {
		rec_t r = rec_at(at);
		if (r.ric == NEWS + out->num) {
			out->count++;
			out->unread = (uint8_t)(out->unread + ((r.flags & F_UNREAD) != 0));
		}
	}
}

bool pkt_pager_rubric(uint8_t i, pkt_pager_rubric_t *out)
{
	bool ok = false;
	LOCK();
	for (unsigned k = 0; k < 2u * pg.nknown && !ok; k++) {
		uint8_t at = (uint8_t)(k % pg.nknown);
		if (followed(&pg.cfg, pg.known[at].num) == (k < pg.nknown) && i-- == 0) {
			rubric_out(at, out);
			ok = true;
		}
	}
	UNLOCK();
	return ok;
}

bool pkt_pager_rubric_find(uint8_t num, pkt_pager_rubric_t *out)
{
	LOCK();
	int at = known_at(num);
	if (at >= 0) {
		rubric_out((uint8_t)at, out);
	}
	UNLOCK();
	return at >= 0;
}

bool pkt_pager_follow(uint8_t num, bool on)
{
	pkt_pager_cfg_t c;
	if (num == 0 || num > PKT_RUBRIC_MAX) {
		return false;
	}
	pkt_pager_get_cfg(&c);
	uint8_t bit = (uint8_t)(1u << (num % 8u));
	c.follow[num / 8u] = (uint8_t)(on ? c.follow[num / 8u] | bit : c.follow[num / 8u] & ~bit);
	return pkt_pager_set_cfg(&c);
}

// --- The radio task ---

uint8_t pkt_pager_mode(uint32_t *hz)
{
	LOCK();
	uint8_t m = pg.cfg.mode;
	*hz = pg.cfg.hz;
	UNLOCK();
	return m;
}

// Scan's stay: the receiver settles (50 ms), 32 bits of preamble are read, half as much again to spare, and the radio core
// takes a carrier as one only after a few polls: with 50 ms for all but the bits, Scan left 2400 baud preambles it had
// noticed. 512 baud 155 ms, 1200 115, 2400 100; with the FM channel's stay within the preamble (576 bits: 240 ms at 2400)
uint32_t pkt_pager_dwell_ms(void)
{
	return 85u + 36000u / pg.cfg.baud;
}

void pkt_pager_rx_start(void)
{
	pkt_pocsag_stats_t keep = rx.stats;
	rx_baud = pg.cfg.baud;
	(void)pkt_pocsag_rx_init(&rx, rx_baud, on_page, NULL);
	rx.stats = keep;
	LOCK();
	pg.v.running = true;
	UNLOCK();
}

static void publish(void)
{
	LOCK();
	pg.v.rx = rx.stats;
	UNLOCK();
}

void pkt_pager_rx(const int16_t *s, size_t n, uint32_t now_ms)
{
	rx_now = now_ms;
	pkt_pocsag_rx(&rx, s, n);
	publish();
}

void pkt_pager_rx_stop(uint32_t now_ms)
{
	rx_now = now_ms;
	pkt_pocsag_rx_end(&rx);
	publish();
	LOCK();
	pg.v.running = false;
	UNLOCK();
}

static bool wide = true;
bool pkt_pager_wide(void) { return wide; }
#if CONFIG_POCSAG_TX
void pkt_pager_wide_set(bool w) { wide = w; }
#endif

bool pkt_pager_rx_busy(void) { return pkt_pocsag_rx_busy(&rx); }
bool pkt_pager_rx_stale(void) { return rx_baud != pg.cfg.baud; }
#endif
