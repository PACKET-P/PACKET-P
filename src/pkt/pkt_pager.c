// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The pager's settings and pages (pkt_pager.h)
#include "config.h"
#if CONFIG_PAGER	// the whole file
#include "pkt/pkt_pager.h"

#include <string.h>

#include "aprs/aprs.h"
#include "aprs/aprs_int.h"	// the engine's lock: the pager's few words are held as shortly as its own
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

static struct {
	pkt_pager_cfg_t cfg;
	pkt_pager_view_t v;
	uint16_t used;
	uint8_t pool[PKT_PAGER_POOL];
} pg;
// The radio task's alone
static pkt_pocsag_rx_t rx;
static uint16_t rx_baud;
static uint32_t rx_now;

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
	return c->mode < PKT_PAGER_MODES && pkt_pocsag_baud_ok(c->baud) && c->hz != 0;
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
	if (!pkt_pager_cfg_ok(&c)) {
		pkt_pager_cfg_default(&c);
	}
	LOCK();
	pg.cfg = c;
	UNLOCK();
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
	s->pager_flags = (uint8_t)(n.mode | (n.baud == 512u ? 4u : n.baud == 2400u ? 8u : 0u) | (n.all ? 0x10u : 0u));
	settings_end(hal_millis());
	LOCK();
	pg.cfg = n;
	UNLOCK();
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

// --- The pages kept ---

static rec_t rec_at(uint16_t at)
{
	rec_t r;
	memcpy(&r, &pg.pool[at], REC);	// records lie at any address
	return r;
}

// Where page i from the newest starts (lock held; i < count)
static uint16_t rec_find(uint8_t i)
{
	uint16_t at = 0;
	for (uint8_t k = (uint8_t)(pg.v.count - 1u - i); k > 0; k--) {
		at = (uint16_t)(at + REC + rec_at(at).len);
	}
	return at;
}

static void rec_drop(uint16_t at)
{
	rec_t r = rec_at(at);
	uint16_t n = (uint16_t)(REC + r.len);
	memmove(&pg.pool[at], &pg.pool[at + n], (size_t)(pg.used - at - n));
	pg.used = (uint16_t)(pg.used - n);
	pg.v.count--;
	pg.v.unread = (uint8_t)(pg.v.unread - ((r.flags & F_UNREAD) != 0));
}

static bool repeated(const pkt_pocsag_page_t *p, uint32_t now_ms)
{
	uint16_t at = 0;
	for (uint8_t i = 0; i < pg.v.count; i++) {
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
	for (unsigned i = 0; i < PKT_PAGER_RICS; i++) {
		any = any || pg.cfg.ric[i] != 0;
		ours = ours || (pg.cfg.ric[i] != 0 && pg.cfg.ric[i] == p->ric);
	}
	ours = ours || !any;	// no RIC set yet: every page counts as ours
	if (!ours && !pg.cfg.all) {
		pg.v.others++;
	} else if (repeated(p, rx_now)) {
		pg.v.repeats++;
	} else {
		while (pg.used + REC + p->len > PKT_PAGER_POOL || pg.v.count == 0xFFu) {
			rec_drop(0);
		}
		rec_t r = { .ric = p->ric, .ms = rx_now, .func = p->func, .kind = p->kind, .lost = p->lost, .len = p->len,
			    .flags = (uint8_t)(F_UNREAD | (ours ? F_OURS : 0u)) };
		memcpy(&pg.pool[pg.used], &r, REC);
		memcpy(&pg.pool[pg.used + REC], p->text, p->len);
		pg.used = (uint16_t)(pg.used + REC + p->len);
		pg.v.count++;
		pg.v.unread++;
		pg.v.serial++;
	}
	UNLOCK();
}

void pkt_pager_view(pkt_pager_view_t *v)
{
	LOCK();
	*v = pg.v;
	UNLOCK();
}

bool pkt_pager_get(uint8_t i, pkt_pager_page_t *out, bool read)
{
	LOCK();
	bool ok = i < pg.v.count;
	if (ok) {
		uint16_t at = rec_find(i);
		rec_t r = rec_at(at);
		out->ric = r.ric;
		out->ms = r.ms;
		out->func = r.func;
		out->kind = r.kind;
		out->lost = r.lost;
		out->ours = (r.flags & F_OURS) != 0;
		out->unread = (r.flags & F_UNREAD) != 0;
		memcpy(out->text, &pg.pool[at + REC], r.len);
		out->text[r.len] = 0;
		if (read && out->unread) {
			r.flags &= (uint8_t)~F_UNREAD;
			memcpy(&pg.pool[at], &r, REC);
			pg.v.unread--;
		}
	}
	UNLOCK();
	return ok;
}

bool pkt_pager_delete(uint8_t i)
{
	LOCK();
	bool ok = i < pg.v.count;
	if (ok) {
		rec_drop(rec_find(i));
	}
	UNLOCK();
	return ok;
}

void pkt_pager_clear(void)
{
	LOCK();
	pg.used = 0;
	pg.v.count = pg.v.unread = 0;
	UNLOCK();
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
