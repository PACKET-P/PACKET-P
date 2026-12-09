// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A bench capture of a live demodulator's input (pkt_cap.h)
#include "pkt_cap.h"

#include "config.h"

#if CONFIG_AIR_RAW || CONFIG_PKT_DIAG
#if CONFIG_PKT_DIAG
static int16_t *volatile ring;	// pkt_cap_buffer's
static volatile uint32_t size;
static uint32_t after;
#else
static int16_t ring0[PKT_CAP_SAMPLES];
static int16_t *ring = ring0;
static uint32_t size = PKT_CAP_SAMPLES, after = PKT_CAP_AFTER;
#endif
static uint32_t w;		// samples written (free running)
static volatile int32_t left = -2;	// -2 off, -1 running, > 0 counting down after the trigger, 0 frozen
static uint8_t mask = PKT_CAP_ON_BAD, why;
static uint32_t trig;

static void start(int32_t l, uint8_t m)
{
	left = -2;	// the feed stops first: an arm from the debug link task while the radio task feeds
	w = 0;
	why = PKT_CAP_WHY_NONE;
	mask = m;
	left = size == 0 ? -2 : l;
}

void pkt_cap_arm_on(uint8_t m)
{
	start(-1, m);
}

void pkt_cap_arm(void)
{
	start(-1, PKT_CAP_ON_BAD);
}

void pkt_cap_arm_once(void)
{
	start((int32_t)size, 0);	// counts down from the first sample: a full ring, then frozen
	why = PKT_CAP_WHY_FULL;
	trig = 0;
}

void pkt_cap_feed(const int16_t *s, size_t n)
{
	if (left == -2 || left == 0) {
		return;
	}
	int16_t *r = ring;
	uint32_t z = size;
	if (r == NULL || z == 0) {
		return;
	}
	for (size_t i = 0; i < n; i++) {
		r[w++ % z] = s[i];
	}
	if (left > 0) {
		left -= (int32_t)n;
		if (left <= 0) {
			left = 0;
		}
	}
}

void pkt_cap_event(uint8_t y)
{
	uint8_t need = y == PKT_CAP_WHY_GOOD ? PKT_CAP_ON_GOOD : PKT_CAP_ON_BAD;
	if (left == -1 && (mask & need) != 0) {
		why = y;
		trig = w;
		left = (int32_t)(after == 0 ? 1u : after);
	}
}

void pkt_cap_trigger(void)
{
	pkt_cap_event(PKT_CAP_WHY_BAD);
}

uint16_t pkt_cap_read(uint32_t off, int16_t *out, uint16_t max, bool *frozen)
{
	*frozen = left == 0;
	const int16_t *r = ring;
	uint32_t z = size;
	if (r == NULL || z == 0) {
		return 0;
	}
	uint32_t have = w < z ? w : z, first = w - have;
	uint16_t k = 0;
	while (k < max && off + k < have) {
		out[k] = r[(first + off + k) % z];
		k++;
	}
	return k;
}

void pkt_cap_info(pkt_cap_info_t *i)
{
	int32_t l = left;
	i->state = (int8_t)(l > 0 ? 1 : l);
	i->why = why;
	i->mask = mask;
	i->size = size;
	i->after = after;
	i->fed = w;
	i->have = w < size ? w : size;
	i->trig = trig;
}

uint32_t pkt_cap_fed(void)
{
	return w;
}

#if CONFIG_PKT_DIAG
void pkt_cap_buffer(int16_t *buf, uint32_t n, uint32_t aft)
{
	left = -2;
	ring = buf;
	size = buf == NULL ? 0u : n;
	after = aft < n ? aft : n / 2u;
	w = 0;
}

bool pkt_cap_has_buffer(void)
{
	return ring != NULL;
}

void pkt_cap_revoke(void)
{
	pkt_cap_buffer(NULL, 0, 0);
}
#endif
#else
void pkt_cap_arm(void) {}
void pkt_cap_arm_on(uint8_t m) { (void)m; }
void pkt_cap_arm_once(void) {}
void pkt_cap_feed(const int16_t *s, size_t n) { (void)s; (void)n; }
void pkt_cap_trigger(void) {}
void pkt_cap_event(uint8_t y) { (void)y; }
uint16_t pkt_cap_read(uint32_t off, int16_t *out, uint16_t max, bool *frozen)
{
	(void)off; (void)out; (void)max;
	*frozen = false;
	return 0;
}
void pkt_cap_info(pkt_cap_info_t *i)
{
	*i = (pkt_cap_info_t){ .state = -2 };
}
uint32_t pkt_cap_fed(void) { return 0; }
#endif
