// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// NET/ROM layer 4 circuits (netrom_circ.h)
#include "netrom_circ.h"

#include <string.h>

#define SLOT(s)	((s) & (NR_CIRC_WINDOW - 1u))

_Static_assert(NR_CIRC_WINDOW == 1u || NR_CIRC_WINDOW == 2u || NR_CIRC_WINDOW == 4u, "NR_CIRC_WINDOW: 1, 2 or 4");

static bool due(uint32_t at, uint32_t now)
{
	return at != 0 && (int32_t)(now - at) >= 0;
}

static uint32_t at_(uint32_t now, uint32_t ms)
{
	return (now + ms) | 1u;	// never 0 (stopped)
}

// A frame to the circuit's peer
static void put(nr_circs_t *cs, const nr_circ_t *c, uint8_t op, uint8_t flags, uint8_t b2, uint8_t b3,
		const uint8_t *pay, size_t n)
{
	uint8_t pkt[NR_L4_LEN + NR_INFO_MAX];
	nr_l4_t h = { { c->peer_idx, c->peer_id, b2, b3 }, op, flags };
	nr_l4_write(pkt, &h);
	if (n)
		memcpy(pkt + NR_L4_LEN, pay, n);
	cs->ops->send(&c->peer_node, pkt, NR_L4_LEN + n, cs->ctx);
}

static uint8_t idx(const nr_circs_t *cs, const nr_circ_t *c)
{
	return (uint8_t)(c - cs->c);
}

static void drop(nr_circs_t *cs, nr_circ_t *c, nr_circ_event_t ev)
{
	uint8_t i = idx(cs, c);
	memset(c, 0, sizeof(*c));
	cs->ops->event(i, ev, cs->ctx);
}

static uint8_t new_id(nr_circs_t *cs)
{
	if (++cs->next_id == 0)
		cs->next_id = 1;
	return cs->next_id;
}

void nr_circ_init(nr_circs_t *cs, const nr_circ_ops_t *ops, void *ctx, const ax25l_addr_t *me)
{
	memset(cs, 0, sizeof(*cs));
	cs->ops = ops;
	cs->ctx = ctx;
	cs->me = *me;
	cs->window = NR_CIRC_WINDOW;
	cs->t1_ms = 60000;
	cs->t2_ms = 1000;
	cs->n2 = 3;
}

static void send_conreq(nr_circs_t *cs, nr_circ_t *c)
{
	uint8_t pay[17];
	nr_conreq_t r = { c->window, c->user, cs->me, false, 0 };
	size_t n = nr_conreq_write(pay, &r);
	nr_circ_t tmp = *c;	// the peer's index and id aren't known yet: a request carries our own pair
	tmp.peer_idx = idx(cs, c);
	tmp.peer_id = c->id;
	put(cs, &tmp, NR_OP_CONREQ, 0, 0, 0, pay, n);
}

int nr_circ_connect(nr_circs_t *cs, const ax25l_addr_t *node, const ax25l_addr_t *user, uint32_t now)
{
	for (uint8_t i = 0; i < NR_CIRCUITS; i++) {
		nr_circ_t *c = &cs->c[i];
		if (c->state != NRC_FREE)
			continue;
		memset(c, 0, sizeof(*c));
		c->state = NRC_CONNECTING;
		c->outbound = true;
		c->id = new_id(cs);
		c->peer_node = *node;
		c->user = *user;
		c->window = cs->window;
		c->tries = 1;
		c->t1_at = at_(now, cs->t1_ms);
		send_conreq(cs, c);
		return i;
	}
	return -1;
}

size_t nr_circ_room(const nr_circs_t *cs, uint8_t i)
{
	if (i >= NR_CIRCUITS || cs->c[i].state != NRC_CONNECTED)
		return 0;
	const nr_circ_t *c = &cs->c[i];
	uint8_t out = (uint8_t)(c->vs - c->va);
	uint8_t w = c->window < NR_CIRC_WINDOW ? c->window : (uint8_t)NR_CIRC_WINDOW;
	return out >= w ? 0 : (size_t)(w - out) * NR_INFO_MAX;
}

static void send_info(nr_circs_t *cs, nr_circ_t *c, uint8_t seq)
{
	put(cs, c, NR_OP_INFO, 0, seq, c->vr, c->slot[SLOT(seq)], c->slot_len[SLOT(seq)]);
	c->ack_due = false;
	c->t2_at = 0;
}

size_t nr_circ_send(nr_circs_t *cs, uint8_t i, const uint8_t *d, size_t n, uint32_t now)
{
	if (i >= NR_CIRCUITS || cs->c[i].state != NRC_CONNECTED)
		return 0;
	nr_circ_t *c = &cs->c[i];
	size_t done = 0;
	uint8_t w = c->window < NR_CIRC_WINDOW ? c->window : (uint8_t)NR_CIRC_WINDOW;
	// Frames wait for the peer's choke to clear but are kept in the window meanwhile
	while (done < n && (uint8_t)(c->vs - c->va) < w) {
		size_t k = n - done < NR_INFO_MAX ? n - done : NR_INFO_MAX;
		uint8_t seq = c->vs;
		memcpy(c->slot[SLOT(seq)], d + done, k);
		c->slot_len[SLOT(seq)] = (uint8_t)k;
		c->vs = (uint8_t)(c->vs + 1u);
		done += k;
		if (!c->peer_choke) {
			send_info(cs, c, seq);
			if (c->t1_at == 0)
				c->t1_at = at_(now, cs->t1_ms);
		}
	}
	return done;
}

void nr_circ_disconnect(nr_circs_t *cs, uint8_t i, uint32_t now)
{
	if (i >= NR_CIRCUITS)
		return;
	nr_circ_t *c = &cs->c[i];
	if (c->state == NRC_CONNECTING) {
		drop(cs, c, NRC_EV_DISCONNECTED);	// nothing to release yet
		return;
	}
	if (c->state != NRC_CONNECTED)
		return;
	c->state = NRC_DISCONNECTING;
	c->tries = 1;
	c->t1_at = at_(now, cs->t1_ms);
	c->t2_at = 0;
	put(cs, c, NR_OP_DISCREQ, 0, 0, 0, NULL, 0);
}

size_t nr_circ_active(const nr_circs_t *cs)
{
	size_t n = 0;
	for (uint8_t i = 0; i < NR_CIRCUITS; i++)
		n += cs->c[i].state != NRC_FREE ? 1u : 0u;
	return n;
}

// Resend what the peer hasn't acknowledged, from V(A)
static void resend(nr_circs_t *cs, nr_circ_t *c, uint32_t now)
{
	if (c->peer_choke)
		return;
	for (uint8_t s = c->va; s != c->vs; s = (uint8_t)(s + 1u))
		send_info(cs, c, s);
	if (c->va != c->vs)
		c->t1_at = at_(now, cs->t1_ms);
}

static void take_ack(nr_circs_t *cs, nr_circ_t *c, uint8_t nr, uint32_t now)
{
	// nr is the next frame the peer expects: it has everything before it, if that's within what we've sent
	if ((uint8_t)(nr - c->va) > (uint8_t)(c->vs - c->va))
		return;
	if (nr != c->va) {
		c->va = nr;
		c->tries = 0;
		c->t1_at = c->va == c->vs ? 0 : at_(now, cs->t1_ms);
	}
}

void nr_circ_rx(nr_circs_t *cs, const ax25l_addr_t *origin, const uint8_t *pkt, size_t n, uint32_t now)
{
	nr_l4_t h;
	if (!nr_l4_read(pkt, n, &h))
		return;
	const uint8_t *pay = pkt + NR_L4_LEN;
	size_t pn = n - NR_L4_LEN;

	if (h.op == NR_OP_CONREQ) {
		nr_conreq_t r;
		if (!nr_conreq_read(pay, pn, &r))
			return;
		// A repeated request (ours was lost on the way back) finds its circuit again by who and which pair
		for (uint8_t i = 0; i < NR_CIRCUITS; i++) {
			nr_circ_t *c = &cs->c[i];
			if (c->state == NRC_CONNECTED && !c->outbound && c->peer_idx == h.b[0] && c->peer_id == h.b[1] &&
			    nr_addr_eq(&c->peer_node, origin)) {
				put(cs, c, NR_OP_CONACK, 0, i, c->id, &c->window, 1);	// b2, b3: our index and id
				return;
			}
		}
		nr_circ_t tmp = { .peer_idx = h.b[0], .peer_id = h.b[1], .peer_node = *origin };
		for (uint8_t i = 0; i < NR_CIRCUITS; i++) {
			nr_circ_t *c = &cs->c[i];
			if (c->state != NRC_FREE)
				continue;
			memset(c, 0, sizeof(*c));
			c->state = NRC_CONNECTED;
			c->id = new_id(cs);
			c->peer_idx = h.b[0];
			c->peer_id = h.b[1];
			c->peer_node = *origin;
			c->user = r.user;
			c->window = r.window && r.window < cs->window ? r.window : cs->window;
			if (cs->ops->incoming(i, &r, cs->ctx)) {
				uint8_t w = c->window;
				// Our acknowledgement names the peer's pair (b0, b1) and ours (b2, b3)
				put(cs, c, NR_OP_CONACK, 0, i, c->id, &w, 1);
			} else {
				tmp.id = 0;
				put(cs, &tmp, NR_OP_CONACK, NR_F_CHOKE, 0, 0, NULL, 0);	// refused
				memset(c, 0, sizeof(*c));
			}
			return;
		}
		put(cs, &tmp, NR_OP_CONACK, NR_F_CHOKE, 0, 0, NULL, 0);	// no circuit free: refused
		return;
	}

	// Everything else is for one of our circuits, by index and id
	if (h.b[0] >= NR_CIRCUITS)
		return;
	nr_circ_t *c = &cs->c[h.b[0]];
	if (c->state == NRC_FREE || c->id != h.b[1] || !nr_addr_eq(&c->peer_node, origin))
		return;

	switch (h.op) {
	case NR_OP_CONACK:
		if (c->state != NRC_CONNECTING)
			return;
		if (h.flags & NR_F_CHOKE) {
			drop(cs, c, NRC_EV_REFUSED);
			return;
		}
		c->state = NRC_CONNECTED;
		c->peer_idx = h.b[2];
		c->peer_id = h.b[3];
		if (pn >= 1 && pay[0] && pay[0] < c->window)
			c->window = pay[0];
		c->tries = 0;
		c->t1_at = 0;
		cs->ops->event(idx(cs, c), NRC_EV_CONNECTED, cs->ctx);
		return;
	case NR_OP_DISCREQ:
		put(cs, c, NR_OP_DISCACK, 0, 0, 0, NULL, 0);
		drop(cs, c, NRC_EV_DISCONNECTED);
		return;
	case NR_OP_DISCACK:
		if (c->state == NRC_DISCONNECTING)
			drop(cs, c, NRC_EV_DISCONNECTED);
		return;
	default:
		break;
	}
	if (c->state != NRC_CONNECTED)
		return;
	if (h.op == NR_OP_INFACK || h.op == NR_OP_INFO) {
		bool was_choked = c->peer_choke;
		c->peer_choke = (h.flags & NR_F_CHOKE) != 0;
		take_ack(cs, c, h.b[3], now);
		if (h.op == NR_OP_INFACK) {
			if (h.flags & NR_F_NAK)
				resend(cs, c, now);
			else if (was_choked && !c->peer_choke)
				resend(cs, c, now);
			return;
		}
		if (was_choked && !c->peer_choke)
			resend(cs, c, now);
		uint8_t seq = h.b[2];
		if (seq == c->vr) {
			if (pn == 0 || cs->ops->deliver(idx(cs, c), pay, pn, cs->ctx)) {
				c->vr = (uint8_t)(c->vr + 1u);
				if (!c->ack_due) {
					c->ack_due = true;
					c->t2_at = at_(now, cs->t2_ms);
				}
			}
			// not taken: no acknowledgement, the peer sends it again after its T1
		} else if ((uint8_t)(c->vr - seq) <= 128u) {
			// a repeat of something we have: say so again
			c->ack_due = true;
			c->t2_at = at_(now, 1);
		} else {
			put(cs, c, NR_OP_INFACK, NR_F_NAK, 0, c->vr, NULL, 0);	// a gap: ask for it
			c->ack_due = false;
			c->t2_at = 0;
		}
	}
}

void nr_circ_tick(nr_circs_t *cs, uint32_t now)
{
	for (uint8_t i = 0; i < NR_CIRCUITS; i++) {
		nr_circ_t *c = &cs->c[i];
		if (c->state == NRC_FREE)
			continue;
		if (due(c->t2_at, now) && c->state == NRC_CONNECTED) {
			c->t2_at = 0;
			if (c->ack_due) {
				c->ack_due = false;
				put(cs, c, NR_OP_INFACK, 0, 0, c->vr, NULL, 0);
			}
		}
		if (!due(c->t1_at, now))
			continue;
		c->t1_at = 0;
		if (c->tries >= cs->n2) {
			drop(cs, c, c->state == NRC_CONNECTING ? NRC_EV_REFUSED : NRC_EV_DISCONNECTED);
			continue;
		}
		c->tries++;
		switch (c->state) {
		case NRC_CONNECTING:
			send_conreq(cs, c);
			c->t1_at = at_(now, cs->t1_ms);
			break;
		case NRC_DISCONNECTING:
			put(cs, c, NR_OP_DISCREQ, 0, 0, 0, NULL, 0);
			c->t1_at = at_(now, cs->t1_ms);
			break;
		default:
			resend(cs, c, now);
			if (c->t1_at == 0 && c->va != c->vs)
				c->t1_at = at_(now, cs->t1_ms);
			break;
		}
	}
}
