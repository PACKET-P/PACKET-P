// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Several AX.25 links at once (ax25_pool.h)
#include "ax25_pool.h"

#include <string.h>

static void link_send(const uint8_t *f, size_t n, void *ctx)
{
	ax25_pool_slot_t *s = ctx;
	s->pool->ops->send(f, n, s->pool->ctx);
}

// For frames that belong to no link (the DM for a station we have no slot for): the pool itself is the context
static void pool_send(const uint8_t *f, size_t n, void *ctx)
{
	ax25_pool_t *p = ctx;
	p->ops->send(f, n, p->ctx);
}

static void link_deliver(const uint8_t *d, size_t n, void *ctx)
{
	ax25_pool_slot_t *s = ctx;
	if (s->pool->ops->deliver)
		s->pool->ops->deliver(s->index, s->l.rx_pid, d, n, s->pool->ctx);
}

static void link_event(ax25_event_t ev, void *ctx)
{
	ax25_pool_slot_t *s = ctx;
	if (s->pool->ops->event)
		s->pool->ops->event(s->index, ev, s->pool->ctx);
}

static bool same_addr(const ax25l_addr_t *a, const ax25l_addr_t *b)
{
	return a->ssid == b->ssid && strcmp(a->call, b->call) == 0;
}

void ax25_pool_init(ax25_pool_t *p, ax25_pool_slot_t *slots, uint8_t n, const ax25_pool_ops_t *ops, void *ctx,
		    const char *call, uint8_t ssid)
{
	memset(p, 0, sizeof(*p));
	p->slot = slots;
	p->n = n;
	p->ops = ops;
	p->ctx = ctx;
	p->accept = true;
	p->link_ops.send = link_send;
	p->link_ops.deliver = link_deliver;
	p->link_ops.event = link_event;
	(void)ax25l_addr_parse(call, &p->me);
	p->me.ssid = (uint8_t)(ssid & 15u);
	for (uint8_t i = 0; i < n; i++) {
		slots[i].pool = p;
		slots[i].index = i;
		ax25_link_init(&slots[i].l, &p->link_ops, &slots[i], call, ssid);
		slots[i].l.accept = true;
	}
}

bool ax25_pool_rx(ax25_pool_t *p, const uint8_t *f, size_t n, uint32_t now)
{
	if (!ax25l_frame_for(f, n, &p->me))
		return false;
	// A link in use takes its own station's frames
	for (uint8_t i = 0; i < p->n; i++)
		if (p->slot[i].l.state != AX25_DISCONNECTED && ax25_link_rx(&p->slot[i].l, f, n, now))
			return true;
	// Otherwise a free slot meets the newcomer: an incoming SABM is taken (or refused with DM when accept is off)
	for (uint8_t i = 0; i < p->n; i++) {
		if (p->slot[i].l.state == AX25_DISCONNECTED) {
			p->slot[i].l.accept = p->accept;
			return ax25_link_rx(&p->slot[i].l, f, n, now);
		}
	}
	// No slot free: DM, so the station gives up or tries again later instead of retrying into silence
	const ax25_link_ops_t raw = { .send = pool_send };
	if (ax25_link_refuse(&raw, p, &p->me, f, n)) {
		p->refused++;
		return true;
	}
	return false;
}

void ax25_pool_tick(ax25_pool_t *p, uint32_t now)
{
	for (uint8_t i = 0; i < p->n; i++)
		ax25_link_tick(&p->slot[i].l, now);
}

int ax25_pool_find(const ax25_pool_t *p, const ax25l_addr_t *peer)
{
	for (uint8_t i = 0; i < p->n; i++)
		if (p->slot[i].l.state != AX25_DISCONNECTED && same_addr(&p->slot[i].l.peer, peer))
			return i;
	return -1;
}

int ax25_pool_connect(ax25_pool_t *p, const char *call, uint8_t ssid, const ax25l_addr_t *digis, uint8_t ndigis,
		      uint32_t now)
{
	ax25l_addr_t peer;
	if (!ax25l_addr_parse(call, &peer))
		return -1;
	if (ssid)
		peer.ssid = (uint8_t)(ssid & 15u);
	if (ax25_pool_find(p, &peer) >= 0)
		return -1;
	for (uint8_t i = 0; i < p->n; i++)
		if (p->slot[i].l.state == AX25_DISCONNECTED)
			return ax25_link_connect(&p->slot[i].l, call, ssid, digis, ndigis, now) ? i : -1;
	return -1;
}

ax25_link_t *ax25_pool_link(ax25_pool_t *p, uint8_t i)
{
	return i < p->n ? &p->slot[i].l : NULL;
}

uint8_t ax25_pool_free(const ax25_pool_t *p)
{
	uint8_t c = 0;
	for (uint8_t i = 0; i < p->n; i++)
		if (p->slot[i].l.state == AX25_DISCONNECTED)
		c++;
	return c;
}
