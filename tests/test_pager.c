// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The pager's store (src/pkt/pkt_pager.c) and DAPNET's rubrics (src/pkt/pkt_rubric.c): pages handed to it as the decoder
// does. The firmware around it is tests/pager_stub
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "aprs/aprs.h"
#include "aprs/aprs_int.h"
#include "hal_time.h"
#include "settings/settings.h"
#include "pkt/pkt_pager.h"

static int checks, failed;
#define CHECK(x) do { checks++; if (!(x)) { failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

int stub_lock;
static settings_t set;
static uint8_t aprs_mode;
uint32_t hal_millis(void) { return 0; }
void aprs_get_cfg(aprs_cfg_t *c) { c->mode = aprs_mode; }
void aprs_set_cfg(const aprs_cfg_t *c, uint32_t now_ms) { (void)now_ms; aprs_mode = c->mode; }
settings_t *settings_begin(void) { return &set; }
void settings_end(uint32_t now_ms) { (void)now_ms; }
void settings_read_part(void *out, size_t offset, size_t size) { memcpy(out, (uint8_t *)&set + offset, size); }
uint32_t settings_read_field(size_t offset, size_t size)
{
	uint32_t v = 0;
	memcpy(&v, (uint8_t *)&set + offset, size);
	return v;
}

// The decoder: only its callback
static void (*page_cb)(void *ctx, const pkt_pocsag_page_t *p);
bool pkt_pocsag_baud_ok(uint16_t baud) { return baud == 512 || baud == 1200 || baud == 2400; }
bool pkt_pocsag_rx_init(pkt_pocsag_rx_t *r, uint16_t baud, void (*page)(void *, const pkt_pocsag_page_t *), void *ctx)
{
	(void)r; (void)baud; (void)ctx;
	page_cb = page;
	return true;
}
void pkt_pocsag_rx(pkt_pocsag_rx_t *r, const int16_t *s, size_t n) { (void)r; (void)s; (void)n; }
void pkt_pocsag_rx_end(pkt_pocsag_rx_t *r) { (void)r; }

static void page(uint32_t ric, uint8_t func, const char *text, uint8_t lost)
{
	static pkt_pocsag_page_t p;
	memset(&p, 0, sizeof p);
	p.ric = ric;
	p.func = func;
	p.lost = lost;
	p.len = (uint8_t)strlen(text);
	strcpy(p.text, text);
	page_cb(NULL, &p);
	CHECK(stub_lock == 0);
}

static void shifted(char *out, const char *text)
{
	for (; *text; text++)
		*out++ = (char)(*text + 1);
	*out = 0;
}
static void name(uint8_t num, const char *text)
{
	char t[64] = { '1', (char)(num + 0x1F), '*' };
	shifted(t + 3, text);
	page(4512, 3, t, 0);
}
static void news(uint8_t num, uint8_t item, const char *text, int hole)	// hole: this character lost, -1 none
{
	char t[220] = { (char)(num + 0x1F), (char)(item + 0x20) };
	shifted(t + 2, text);
	if (hole >= 0)
		t[hole] = '?';
	page(4520, 3, t, hole >= 0);
}

static pkt_pager_view_t V(void) { pkt_pager_view_t v; pkt_pager_view(&v); return v; }

int main(void)
{
	pkt_pager_page_t p;
	pkt_pager_rubric_t r;
	pkt_pager_cfg_t c;
	pkt_pager_init();
	pkt_pager_rx_start();
	pkt_pager_get_cfg(&c);
	CHECK(!c.rubrics && c.hz == PKT_PAGER_FREQ_DEFAULT);

	// Off: the rubrics' pages are like any other
	c.ric[0] = 88;
	CHECK(pkt_pager_set_cfg(&c));
	news(28, 1, "Hello", -1);
	CHECK(V().others == 1 && V().count == 0 && !pkt_pager_rubric(0, &r));

	// On: heard ones are listed, none kept until followed; a name; nothing alerts (serial) or counts as a page
	c.rubrics = true;
	CHECK(pkt_pager_set_cfg(&c));
	news(28, 1, "Hello", -1);
	name(3, "  Weather UK ");
	CHECK(pkt_pager_rubric(0, &r) && r.num == 3 && !r.followed && strcmp(r.name, "Weather UK") == 0);
	CHECK(pkt_pager_rubric(1, &r) && r.num == 28 && r.name[0] == 0 && r.count == 0 && !pkt_pager_rubric(2, &r));
	CHECK(pkt_pager_follow(28, true) && !pkt_pager_follow(0, true) && !pkt_pager_follow(96, true));
	CHECK(pkt_pager_rubric(0, &r) && r.num == 28 && r.followed);	// followed first
	news(28, 1, "Is it ~on? Yes!", -1);
	CHECK(pkt_pager_news(28, 0, &p, false) && strcmp(p.text, "Is it ~on? Yes!") == 0 && p.func == 1 && p.rubric == 28 && p.unread);
	CHECK(V().news == 1 && V().news_unread == 1 && V().count == 0 && V().serial == 0 && !pkt_pager_get(0, &p, false));

	// The same again: nothing; read, it stays read. Another item beside it; a new text takes the item's place, unread
	CHECK(pkt_pager_news(28, 0, &p, true));
	news(28, 1, "Is it ~on? Yes!", -1);
	CHECK(V().news == 1 && V().news_unread == 0 && V().repeats == 1);
	news(28, 2, "Second", -1);
	news(28, 1, "New first", -1);
	CHECK(V().news == 2 && V().news_unread == 2);
	CHECK(pkt_pager_news(28, 0, &p, false) && strcmp(p.text, "New first") == 0);
	CHECK(pkt_pager_news(28, 1, &p, false) && strcmp(p.text, "Second") == 0 && !pkt_pager_news(28, 2, &p, false));

	// Lost characters: a worse copy changes nothing, a better one mends it; a number lost: which rubric isn't known
	news(28, 2, "Second", 4);
	CHECK(pkt_pager_news(28, 1, &p, false) && strcmp(p.text, "Second") == 0 && V().news == 2);
	news(28, 3, "Third one", 5);
	CHECK(pkt_pager_news(28, 0, &p, true) && strcmp(p.text, "Thi?d one") == 0 && p.lost == 1);
	news(28, 3, "Third one", -1);
	CHECK(pkt_pager_news(28, 0, &p, false) && strcmp(p.text, "Third one") == 0 && p.lost == 0 && !p.unread);
	uint32_t s = V().news_serial;
	news(28, 4, "x", 0);
	news(28, 4, "x", 1);
	CHECK(V().news == 3 && V().news_serial == s && !pkt_pager_rubric_find(32, &r));
	page(4520, 3, "A", 0);				// too short
	page(4520, 3, "", 0);
	page(4512, 3, "1", 0);
	page(4512, 3, "2A*x", 0);
	CHECK(V().news_serial == s);

	// Another function of those addresses, and other addresses, are pages; the activation call is dropped
	uint32_t others = V().others;
	page(4520, 1, "A!x", 0);
	CHECK(V().others == others + 1);
	page(88, 2, "2\"53344x", 0);
	CHECK(V().count == 0);
	page(88, 3, "For us", 0);
	CHECK(V().count == 1 && V().serial == 1 && pkt_pager_get(0, &p, false) && p.rubric == 0 && p.ours);

	// Full: the oldest news makes room for news, and news for pages; news never pushes a page out
	char big[191];
	memset(big, 'a', 190);
	big[190] = 0;
	for (int i = 0; i < 12; i++) {
		big[0] = (char)('a' + i);
		news(28, (uint8_t)(10 + i), big, -1);
	}
	CHECK(V().count == 1 && V().news == 7 && pkt_pager_news(28, 0, &p, false) && p.text[0] == 'l');
	for (int i = 0; i < 7; i++) {
		big[0] = (char)('a' + i);
		page(88, 3, big, 0);
	}
	CHECK(V().count == 7 || V().count == 8);
	uint8_t pages = V().count;
	CHECK(V().news == 0 && V().news_unread == 0);
	news(28, 1, big, -1);
	CHECK(V().count == pages && V().news == 0);
	CHECK(pkt_pager_get(0, &p, false) && p.text[0] == 'g');
	pkt_pager_clear();
	CHECK(V().count == 0 && V().unread == 0 && V().news == 0);

	// Not followed any more: its news goes, the pages and the other rubrics' stay. Rubrics off: all news goes
	CHECK(pkt_pager_follow(3, true));
	news(3, 1, "Rain", -1);
	page(88, 3, "Page", 0);
	news(28, 1, "Ham", -1);
	news(3, 2, "Sun", -1);
	CHECK(V().news == 3 && pkt_pager_rubric(0, &r) && r.num == 3 && r.count == 2 && r.unread == 2);
	CHECK(pkt_pager_follow(3, false));
	CHECK(V().news == 1 && V().count == 1 && pkt_pager_news(28, 0, &p, false) && strcmp(p.text, "Ham") == 0);

	// The settings hold what is followed over a restart
	pkt_pager_init();
	pkt_pager_get_cfg(&c);
	CHECK(c.rubrics && c.ric[0] == 88 && pkt_pager_rubric(0, &r) && r.num == 28 && r.followed);
	c.rubrics = false;
	CHECK(pkt_pager_set_cfg(&c) && V().news == 0 && V().count == 1);
	c.rubrics = true;
	CHECK(pkt_pager_set_cfg(&c));

	// The list full: the followed keep their places; more than it holds can't be followed
	for (uint8_t i = 1; i <= PKT_RUBRIC_MAX; i++)
		news(i, 1, "x", -1);
	CHECK(pkt_pager_rubric(PKT_PAGER_KNOWN - 1, &r) && !pkt_pager_rubric(PKT_PAGER_KNOWN, &r));
	CHECK(pkt_pager_rubric(0, &r) && r.num == 28);
	unsigned ok = 0;
	for (uint8_t i = 1; i <= PKT_RUBRIC_MAX; i++)
		ok += pkt_pager_follow(i, true) && i != 28;
	CHECK(ok == PKT_PAGER_KNOWN - 1u);
	uint8_t last = 0;
	for (uint8_t i = 0; pkt_pager_rubric(i, &r); i++) {
		CHECK(r.followed && r.num > last);
		last = r.num;
	}
	CHECK(stub_lock == 0);
	page(88, 3, "a\x7f" "b", 0);	// no glyph for 0x7F: a space
	pkt_pager_page_t q;
	CHECK(pkt_pager_get(0, &q, true) && strcmp(q.text, "a b") == 0);
	printf("%s: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
	return failed != 0;
}
