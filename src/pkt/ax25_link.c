// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// AX.25 2.0 connected mode, modulo 8 (ax25_link.h)
#include "ax25_link.h"

#include <ctype.h>
#include <string.h>

// Control fields (AX.25 2.0, 4.3)
#define C_SABM		0x2Fu
#define C_DISC		0x43u
#define C_DM		0x0Fu
#define C_UA		0x63u
#define C_FRMR		0x87u
#define C_UI		0x03u
#define C_RR		0x01u
#define C_RNR		0x05u
#define C_REJ		0x09u
#define PF		0x10u
#define PID_NONE	AX25_LINK_PID_NONE
#define SLOT(ns)	((ns) & (AX25_LINK_SLOTS - 1u))

_Static_assert(AX25_LINK_SLOTS == 1u || AX25_LINK_SLOTS == 2u || AX25_LINK_SLOTS == 4u || AX25_LINK_SLOTS == 8u,
	       "AX25_LINK_SLOTS: 1, 2, 4 or 8 (N(S) wraps at 8)");
_Static_assert(AX25_LINK_PACLEN_MAX <= 255u && AX25_LINK_PACLEN_MAX <= AX25_LINK_RX_MAX, "AX25_LINK_PACLEN_MAX");

// ---- addresses ----

bool ax25l_addr_parse(const char *s, ax25l_addr_t *a)
{
	memset(a, 0, sizeof(*a));
	size_t n = 0;
	while (s[n] && s[n] != '-') {
		if (n >= 6 || !isalnum((unsigned char)s[n]))
			return false;
		a->call[n] = (char)toupper((unsigned char)s[n]);
		n++;
	}
	if (n == 0)
		return false;
	if (s[n] == '-') {
		unsigned v = 0;
		const char *p = s + n + 1;
		if (!*p)
			return false;
		for (; *p; p++) {
			if (!isdigit((unsigned char)*p))
				return false;
			v = v * 10u + (unsigned)(*p - '0');
			if (v > 15)
				return false;
		}
		a->ssid = (uint8_t)v;
	}
	return true;
}

void ax25l_addr_text(const ax25l_addr_t *a, char out[10])
{
	size_t n = strlen(a->call);
	memcpy(out, a->call, n);
	if (a->ssid) {
		out[n++] = '-';
		if (a->ssid >= 10)
			out[n++] = '1';
		out[n++] = (char)('0' + a->ssid % 10u);
	}
	out[n] = '\0';
}

static void put_addr(uint8_t *p, const ax25l_addr_t *a, bool bit7, bool last)
{
	for (size_t i = 0; i < 6; i++)
		p[i] = (uint8_t)(((i < strlen(a->call)) ? (uint8_t)a->call[i] : (uint8_t)' ') << 1);
	p[6] = (uint8_t)(0x60u | ((a->ssid & 15u) << 1) | (bit7 ? 0x80u : 0u) | (last ? 1u : 0u));
}

static void get_addr(const uint8_t *p, ax25l_addr_t *a)
{
	size_t n = 0;
	for (size_t i = 0; i < 6; i++) {
		char c = (char)(p[i] >> 1);
		if (c != ' ')
			a->call[n++] = c;
	}
	a->call[n] = '\0';
	a->ssid = (uint8_t)((p[6] >> 1) & 15u);
}

static bool same(const ax25l_addr_t *a, const ax25l_addr_t *b)
{
	return a->ssid == b->ssid && strcmp(a->call, b->call) == 0;
}

// The address field's length (7 x the addresses), 0 if it isn't one
static size_t addr_len(const uint8_t *f, size_t n)
{
	for (size_t k = 0; k < 2u + 8u; k++) {
		if ((k + 1u) * 7u > n)
			return 0;
		if (f[k * 7u + 6u] & 1u)
			return k >= 1 ? (k + 1u) * 7u : 0;
	}
	return 0;
}

bool ax25l_frame_for(const uint8_t *frame, size_t n, const ax25l_addr_t *a)
{
	size_t al = addr_len(frame, n);
	if (al == 0 || al + 1u > n)
		return false;
	ax25l_addr_t d;
	get_addr(frame, &d);
	if (!same(&d, a))
		return false;
	for (size_t k = 2; k * 7u < al; k++)
		if ((frame[k * 7u + 6u] & 0x80u) == 0)
			return false;	// a digipeater still to repeat it
	return true;
}

// ---- frames out ----

// A command (dest C bit set) or response (source C bit set) to the peer, through the digipeaters
static void out(ax25_link_t *l, bool command, uint8_t control, const uint8_t *info, size_t n)
{
	uint8_t f[AX25_LINK_FRAME_MAX];
	size_t k = 0;
	put_addr(f, &l->peer, command, false);
	put_addr(f + 7, &l->me, !command, l->ndigis == 0);
	k = 14;
	for (uint8_t i = 0; i < l->ndigis; i++) {
		put_addr(f + k, &l->digis[i], false, i + 1u == l->ndigis);
		k += 7;
	}
	f[k++] = control;
	if ((control & 1u) == 0 || (control & ~PF) == C_UI) {
		f[k++] = (control & 1u) == 0 ? l->pid : PID_NONE;
		if (n > AX25_LINK_RX_MAX)
			n = AX25_LINK_RX_MAX;
		memcpy(f + k, info, n);
		k += n;
	}
	l->ops->send(f, k, l->ctx);
}

static void s_frame(ax25_link_t *l, uint8_t type, bool command, bool pf)
{
	out(l, command, (uint8_t)((l->vr << 5) | (pf ? PF : 0u) | type), NULL, 0);
	l->ack_pending = false;
	l->t2_at = 0;
}

static uint32_t t1(const ax25_link_t *l)
{
	return l->t1_ms * (1u + 2u * l->ndigis);
}

static void t1_start(ax25_link_t *l, uint32_t now)
{
	l->t1_at = (now + t1(l)) | 1u;	// never 0 (stopped)
}

static void t3_start(ax25_link_t *l, uint32_t now)
{
	l->t3_at = (now + l->t3_ms) | 1u;
}

static bool due(uint32_t at, uint32_t now)
{
	return at != 0 && (int32_t)(now - at) >= 0;
}

static void event(ax25_link_t *l, ax25_event_t ev)
{
	if (l->ops->event)
		l->ops->event(ev, l->ctx);
}

static void clear_link(ax25_link_t *l)
{
	l->vs = l->vr = l->va = 0;
	l->rc = 0;
	l->peer_busy = l->reject_sent = l->ack_pending = l->disc_held = false;
	l->t1_at = l->t2_at = l->t3_at = 0;
	memset(l->slot_len, 0, sizeof l->slot_len);
}

static void to_disconnected(ax25_link_t *l, ax25_event_t ev)
{
	bool held = l->disc_held;
	clear_link(l);
	l->r_len = 0;
	l->state = AX25_DISCONNECTED;
	event(l, ev);
	// A disconnect held while our SABM was unanswered: Disconnected takes it and confirms (figc4.1 t01)
	if (held && ev != AX25_EV_DISCONNECTED)
		event(l, AX25_EV_DISCONNECTED);
}

// ---- I frames ----

static uint8_t outstanding(const ax25_link_t *l)
{
	return (uint8_t)((l->vs - l->va) & 7u);
}

// I frame N(S) = ns, from its slot
static void send_i(ax25_link_t *l, uint8_t ns, bool poll)
{
	out(l, true, (uint8_t)((l->vr << 5) | (poll ? PF : 0u) | (ns << 1)), l->slot[SLOT(ns)], l->slot_len[SLOT(ns)]);
	l->ack_pending = false;	// it carries N(R)
	l->t2_at = 0;
	l->i_out++;
}

// The window: k, but no more than the frames we keep for resending
static uint8_t window(const ax25_link_t *l)
{
	return l->k < AX25_LINK_SLOTS ? l->k : (uint8_t)AX25_LINK_SLOTS;
}

// New I frames while the window, the peer and our queue allow
static void push(ax25_link_t *l, uint32_t now)
{
	if (l->state != AX25_CONNECTED || l->peer_busy)
		return;
	while (l->r_len > 0 && outstanding(l) < window(l)) {
		uint8_t ns = l->vs, n = 0;
		while (n < l->paclen && l->r_len > 0) {
			l->slot[SLOT(ns)][n++] = l->ring[l->r_head];
			l->r_head = (uint16_t)((l->r_head + 1u) % AX25_LINK_SEND_RING);
			l->r_len--;
		}
		l->slot_len[SLOT(ns)] = n;
		send_i(l, ns, false);
		l->vs = (uint8_t)((l->vs + 1u) & 7u);
		if (l->t1_at == 0)
			t1_start(l, now);
		l->t3_at = 0;
	}
}

// The peer's N(R): what it has; false if it acknowledges a frame not sent (an N(R) error)
static bool take_nr(ax25_link_t *l, uint8_t nr, uint32_t now)
{
	if (((nr - l->va) & 7u) > outstanding(l))
		return false;
	if (nr != l->va) {
		l->va = nr;
		l->rc = 0;
		if (l->state == AX25_CONNECTED) {
			if (l->va == l->vs) {
				l->t1_at = 0;
				t3_start(l, now);
			} else {
				t1_start(l, now);	// progress: the next frame's wait starts again
			}
		}
	}
	return true;
}

// Send again from N(S) = from (a REJ, or a poll answered short of V(S))
static void resend_from(ax25_link_t *l, uint8_t from, uint32_t now)
{
	uint8_t end = l->vs;
	for (uint8_t ns = from; ns != end; ns = (uint8_t)((ns + 1u) & 7u))
		send_i(l, ns, false);
	if (from != end) {
		t1_start(l, now);
		l->retries++;
	}
}

static void establish(ax25_link_t *l, uint32_t now)
{
	clear_link(l);
	out(l, true, C_SABM | PF, NULL, 0);
	t1_start(l, now);
	l->rc = 1;		// RC counts the tries, this the first: N2 tries in all (AX.25 2.2 figc4.7 Establish Data Link)
	l->state = AX25_AWAITING_CONNECTION;
}

// DISC, and wait for its answer: RC from 0, so N2 + 1 DISCs in all (figc4.4 t01, figc4.3's T1 expiry)
static void release(ax25_link_t *l, uint32_t now)
{
	clear_link(l);
	l->r_len = 0;
	out(l, true, C_DISC | PF, NULL, 0);
	t1_start(l, now);
	l->state = AX25_AWAITING_RELEASE;
}

// ---- API ----

void ax25_link_init(ax25_link_t *l, const ax25_link_ops_t *ops, void *ctx, const char *call, uint8_t ssid)
{
	memset(l, 0, sizeof(*l));
	l->ops = ops;
	l->ctx = ctx;
	(void)ax25l_addr_parse(call, &l->me);
	l->me.ssid = (uint8_t)(ssid & 15u);
	l->k = AX25_LINK_SLOTS < 4u ? (uint8_t)AX25_LINK_SLOTS : 4u;
	l->n2 = 10;
	l->paclen = AX25_LINK_PACLEN_MAX;
	l->pid = PID_NONE;
	l->t1_ms = 4000;
	l->t2_ms = 300;
	l->t3_ms = 180000;
	l->state = AX25_DISCONNECTED;
}

bool ax25_link_connect(ax25_link_t *l, const char *call, uint8_t ssid, const ax25l_addr_t *digis, uint8_t ndigis,
		       uint32_t now_ms)
{
	if (l->state != AX25_DISCONNECTED || ndigis > AX25_LINK_DIGIS || !ax25l_addr_parse(call, &l->peer))
		return false;
	if (ssid)
		l->peer.ssid = (uint8_t)(ssid & 15u);
	l->ndigis = ndigis;
	for (uint8_t i = 0; i < ndigis; i++)
		l->digis[i] = digis[i];
	l->r_len = 0;
	establish(l, now_ms);
	return true;
}

void ax25_link_disconnect(ax25_link_t *l, uint32_t now_ms)
{
	switch (l->state) {
	case AX25_AWAITING_CONNECTION:
		l->disc_held = true;	// figc4.2's save: the SABM's answer decides (6.3.1, 6.3.4)
		break;
	case AX25_CONNECTED:
	case AX25_TIMER_RECOVERY:
		release(l, now_ms);
		break;
	default:
		break;
	}
}

void ax25_link_abort(ax25_link_t *l, uint32_t now_ms)
{
	if (l->state == AX25_AWAITING_CONNECTION)
		to_disconnected(l, AX25_EV_DISCONNECTED);
	else
		ax25_link_disconnect(l, now_ms);
}

size_t ax25_link_room(const ax25_link_t *l)
{
	return AX25_LINK_SEND_RING - l->r_len;
}

bool ax25_link_send(ax25_link_t *l, const uint8_t *data, size_t n, uint32_t now_ms)
{
	if (!ax25_link_up(l) || n > ax25_link_room(l))
		return false;
	for (size_t i = 0; i < n; i++)
		l->ring[(l->r_head + l->r_len + i) % AX25_LINK_SEND_RING] = data[i];
	l->r_len = (uint16_t)(l->r_len + n);
	push(l, now_ms);
	return true;
}

bool ax25_link_msg_room(const ax25_link_t *l)
{
	return l->state == AX25_CONNECTED && !l->peer_busy && l->r_len == 0 && outstanding(l) < window(l);
}

bool ax25_link_send_msg(ax25_link_t *l, const uint8_t *data, size_t n, uint32_t now_ms)
{
	if (n == 0 || n > l->paclen || !ax25_link_msg_room(l))
		return false;
	uint8_t ns = l->vs;
	memcpy(l->slot[SLOT(ns)], data, n);
	l->slot_len[SLOT(ns)] = (uint8_t)n;
	send_i(l, ns, false);
	l->vs = (uint8_t)((l->vs + 1u) & 7u);
	if (l->t1_at == 0)
		t1_start(l, now_ms);
	l->t3_at = 0;
	return true;
}

bool ax25_link_refuse(const ax25_link_ops_t *ops, void *ctx, const ax25l_addr_t *me, const uint8_t *f, size_t n)
{
	if (!ax25l_frame_for(f, n, me))
		return false;
	size_t al = addr_len(f, n);
	if ((f[6] & 0x80u) == 0 || (f[13] & 0x80u) != 0)
		return false;	// not a command
	// The path back: the digipeaters in reverse, as an accepted link would use
	ax25l_addr_t src, digis[AX25_LINK_DIGIS];
	uint8_t nd = 0;
	get_addr(f + 7, &src);
	for (size_t k = al / 7u - 1u; k >= 2 && nd < AX25_LINK_DIGIS; k--)
		get_addr(f + k * 7u, &digis[nd++]);
	uint8_t r[7u * (2u + AX25_LINK_DIGIS) + 1u];
	put_addr(r, &src, false, false);
	put_addr(r + 7, me, true, nd == 0);
	size_t k = 14;
	for (uint8_t i = 0; i < nd; i++, k += 7)
		put_addr(r + k, &digis[i], false, i + 1u == nd);
	r[k++] = (uint8_t)(C_DM | (f[al] & PF));
	ops->send(r, k, ctx);
	return true;
}

bool ax25_link_idle(const ax25_link_t *l)
{
	return l->r_len == 0 && l->va == l->vs;
}

bool ax25_link_rx(ax25_link_t *l, const uint8_t *f, size_t n, uint32_t now)
{
	if (!ax25l_frame_for(f, n, &l->me))
		return false;
	size_t al = addr_len(f, n);
	ax25l_addr_t src;
	get_addr(f + 7, &src);
	bool command = (f[6] & 0x80u) != 0 && (f[13] & 0x80u) == 0;
	uint8_t c = f[al];
	bool pf = (c & PF) != 0;
	uint8_t base = (uint8_t)(c & ~PF);
	bool ours = l->state != AX25_DISCONNECTED && same(&src, &l->peer);

	if (!ours) {
		if (l->state != AX25_DISCONNECTED || !command)
			return false;	// another station while we're busy: theirs to retry
		// Disconnected: an incoming SABM, else a DM to anything that asks
		l->peer = src;
		// The path back: the digipeaters in reverse
		l->ndigis = 0;
		for (size_t k = al / 7u - 1u; k >= 2 && l->ndigis < AX25_LINK_DIGIS; k--)
			get_addr(f + k * 7u, &l->digis[l->ndigis++]);
		if (base == C_SABM && l->accept) {
			clear_link(l);
			l->r_len = 0;
			out(l, false, C_UA | (pf ? PF : 0u), NULL, 0);
			l->state = AX25_CONNECTED;
			t3_start(l, now);
			event(l, AX25_EV_CONNECTED);
		} else if (base == C_SABM || base == C_DISC || pf) {
			out(l, false, C_DM | (pf ? PF : 0u), NULL, 0);
		}
		return true;
	}

	switch (l->state) {
	case AX25_AWAITING_CONNECTION:
		if (base == C_UA) {
			bool held = l->disc_held;
			clear_link(l);
			l->state = AX25_CONNECTED;
			t3_start(l, now);
			event(l, AX25_EV_CONNECTED);
			if (held)
				release(l, now);	// the disconnect held while we waited
			else
				push(l, now);
		} else if (base == C_DM) {
			to_disconnected(l, AX25_EV_BUSY);
		} else if (base == C_SABM) {
			bool held = l->disc_held;
			out(l, false, C_UA | (pf ? PF : 0u), NULL, 0);	// both called at once
			clear_link(l);
			l->state = AX25_CONNECTED;
			t3_start(l, now);
			event(l, AX25_EV_CONNECTED);
			if (held)
				release(l, now);
		}
		return true;
	case AX25_AWAITING_RELEASE:
		if (base == C_UA || base == C_DM) {
			to_disconnected(l, AX25_EV_DISCONNECTED);
		} else if (base == C_DISC) {
			out(l, false, C_UA | (pf ? PF : 0u), NULL, 0);
		}
		return true;
	default:
		break;
	}

	// Connected or in timer recovery
	if (base == C_DISC) {
		out(l, false, C_UA | (pf ? PF : 0u), NULL, 0);
		to_disconnected(l, AX25_EV_DISCONNECTED);
		t1_start(l, now);	// figc4.4 t19 (Stop T3, Start T1): it runs out in Disconnected, which ignores it
		return true;
	}
	if (base == C_DM) {
		to_disconnected(l, AX25_EV_DISCONNECTED);
		return true;
	}
	if (base == C_SABM) {
		// The peer reset the link (figc4.4 t13, 6.3.5): DL-ERROR (F); with frames lost (sent unacknowledged or
		// queued) the queue is discarded and layer 3 told of a new connection
		bool lost = l->va != l->vs || l->r_len != 0;
		out(l, false, C_UA | (pf ? PF : 0u), NULL, 0);
		clear_link(l);
		l->r_len = 0;
		l->state = AX25_CONNECTED;
		t3_start(l, now);
		event(l, AX25_EV_RESET);
		if (lost)
			event(l, AX25_EV_CONNECTED);
		return true;
	}
	if (base == C_FRMR || base == C_UA) {
		establish(l, now);	// the link is confused: start it again
		return true;
	}
	if (base == C_UI)
		return true;

	uint8_t nr = (uint8_t)(c >> 5);
	bool recovery = l->state == AX25_TIMER_RECOVERY;
	if ((c & 1u) == 0) {
		// An I frame
		uint8_t ns = (uint8_t)((c >> 1) & 7u);
		size_t info = al + 2u <= n ? n - al - 2u : 0;
		if (!take_nr(l, nr, now)) {
			establish(l, now);
			return true;
		}
		if (ns == l->vr) {
			l->vr = (uint8_t)((l->vr + 1u) & 7u);
			l->reject_sent = false;
			l->i_in++;
			if (info) {
				l->rx_pid = f[al + 1u];
				l->ops->deliver(f + al + 2u, info, l->ctx);
			}
			if (pf) {
				s_frame(l, C_RR, false, true);
			} else if (!l->ack_pending) {
				l->ack_pending = true;
				l->t2_at = (now + l->t2_ms) | 1u;
			}
		} else if (!l->reject_sent || pf) {
			l->reject_sent = true;
			l->rejects++;
			s_frame(l, C_REJ, false, pf);
		}
		if (!recovery)
			push(l, now);
		return true;
	}

	// RR, RNR, REJ
	uint8_t type = (uint8_t)(c & 0x0Fu);
	l->peer_busy = type == C_RNR;
	if (command && pf)
		s_frame(l, C_RR, false, true);	// a poll: our state, at once
	if (!take_nr(l, nr, now)) {
		establish(l, now);
		return true;
	}
	if (recovery) {
		if (!command && pf) {
			// The answer to our poll: back to normal from what the peer has
			l->state = AX25_CONNECTED;
			l->rc = 0;
			l->t1_at = 0;
			if (l->va != l->vs) {
				if (l->peer_busy)
					t1_start(l, now);	// it can't take them yet: poll again later
				else
					resend_from(l, l->va, now);	// what it hasn't got, again
			} else {
				t3_start(l, now);
			}
			push(l, now);
		}
		return true;
	}
	if (type == C_REJ) {
		resend_from(l, nr, now);
	}
	if (l->peer_busy) {
		if (l->t1_at == 0)
			t1_start(l, now);	// poll it when T1 runs out (figc4.7 Check I Frame Acknowledged)
		l->t3_at = 0;
	}
	push(l, now);
	return true;
}

void ax25_link_tick(ax25_link_t *l, uint32_t now)
{
	if (due(l->t2_at, now) && ax25_link_up(l) && l->ack_pending)
		s_frame(l, C_RR, false, false);	// T2: an acknowledgement no I frame carried
	if (due(l->t1_at, now)) {
		l->t1_at = 0;
		switch (l->state) {
		case AX25_AWAITING_CONNECTION:
			if (l->rc >= l->n2) {	// N2 tries in all, the first counted (AX.25 2.2 6.7.1.3, figc4.2/4.3)
				to_disconnected(l, AX25_EV_FAILED);
			} else {
				l->rc++;
				out(l, true, C_SABM | PF, NULL, 0);
				t1_start(l, now);
				l->retries++;
			}
			break;
		case AX25_AWAITING_RELEASE:
			if (l->rc >= l->n2) {	// N2 tries in all, the first counted (AX.25 2.2 6.7.1.3, figc4.2/4.3)
				to_disconnected(l, AX25_EV_DISCONNECTED);
			} else {
				l->rc++;
				out(l, true, C_DISC | PF, NULL, 0);
				t1_start(l, now);
			}
			break;
		case AX25_CONNECTED:
			l->rc = 1;
			l->state = AX25_TIMER_RECOVERY;
			s_frame(l, C_RR, true, true);	// enquiry: what have you got?
			t1_start(l, now);
			l->retries++;
			break;
		case AX25_TIMER_RECOVERY:
			if (l->rc >= l->n2) {	// N2 tries in all, the first counted (AX.25 2.2 6.7.1.3, figc4.2/4.3)
				out(l, false, C_DM, NULL, 0);
				to_disconnected(l, AX25_EV_FAILED);
			} else {
				l->rc++;
				s_frame(l, C_RR, true, true);
				t1_start(l, now);
				l->retries++;
			}
			break;
		default:
			break;
		}
	}
	if (due(l->t3_at, now) && l->state == AX25_CONNECTED) {
		l->t3_at = 0;
		l->rc = 1;
		l->state = AX25_TIMER_RECOVERY;	// idle too long: is the peer still there?
		s_frame(l, C_RR, true, true);
		t1_start(l, now);
	}
}
