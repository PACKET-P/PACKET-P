// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A tiny NET/ROM node (pkt_node.h)
#include "pkt_node.h"

#include <string.h>

#define PEND_MAX_AGE_MS	90000u

// ---- small helpers ----

static bool due(uint32_t at, uint32_t now)
{
	return at != 0 && (int32_t)(now - at) >= 0;
}

static ax25_link_t *link_of(pkt_node_t *n, uint8_t i)
{
	return ax25_pool_link(&n->pool, i);
}

// The address field's length (7 per address, ending at the one with bit 0 set); 0 if it isn't one
static size_t addr_len(const uint8_t *f, size_t len)
{
	for (size_t k = 0; k < 10; k++) {
		if ((k + 1u) * 7u > len)
			return 0;
		if (f[k * 7u + 6u] & 1u)
			return k >= 1 ? (k + 1u) * 7u : 0;
	}
	return 0;
}

// "CALL" or "CALL-n"
static void fmt_addr(char out[10], const ax25l_addr_t *a)
{
	ax25l_addr_text(a, out);
}

static void upper(char *s)
{
	for (; *s; s++)
		if (*s >= 'a' && *s <= 'z')
			*s = (char)(*s - 32);
}

// Text without stdio (snprintf costs the radio 28 KB of flash): a bounded buffer built up with cat and num
typedef struct {
	char *b;
	size_t cap, n;
} text_t;

static void cat(text_t *t, const char *s)
{
	while (*s && t->n + 1u < t->cap)
		t->b[t->n++] = *s++;
	t->b[t->n] = '\0';
}

static void num(text_t *t, unsigned v)
{
	char d[11];
	size_t k = 0;
	do {
		d[k++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && k < sizeof d);
	while (k && t->n + 1u < t->cap)
		t->b[t->n++] = d[--k];
	t->b[t->n] = '\0';
}

static void put_text(char *dst, size_t cap, const char *src)
{
	text_t t = { dst, cap, 0 };
	t.b[0] = '\0';
	cat(&t, src);
}

// ---- sessions: a user's side of a connection, over a link or a circuit ----

static node_sess_t *sess_find(pkt_node_t *n, node_sk_t kind, uint8_t idx)
{
	for (size_t i = 0; i < NODE_SESSIONS; i++)
		if (n->sess[i].kind == kind && n->sess[i].idx == idx)
			return &n->sess[i];
	return NULL;
}

static node_sess_t *sess_new(pkt_node_t *n, node_sk_t kind, uint8_t idx)
{
	for (size_t i = 0; i < NODE_SESSIONS; i++)
		if (n->sess[i].kind == SK_NONE) {
			memset(&n->sess[i], 0, sizeof n->sess[i]);
			n->sess[i].kind = kind;
			n->sess[i].idx = idx;
			return &n->sess[i];
		}
	return NULL;
}

static size_t tr_room(pkt_node_t *n, const node_sess_t *s)
{
	if (s->kind == SK_LINK) {
		ax25_link_t *l = link_of(n, s->idx);
		return l && ax25_link_up(l) ? ax25_link_room(l) : 0;
	}
	return nr_circ_room(&n->circs, s->idx);
}

static void tr_send(pkt_node_t *n, const node_sess_t *s, const uint8_t *d, size_t len)
{
	if (s->kind == SK_LINK)
		(void)ax25_link_send(link_of(n, s->idx), d, len, n->now);
	else
		(void)nr_circ_send(&n->circs, s->idx, d, len, n->now);
}

// Data for the user (or the far end) of a session: all of it now, or queued, or refused (false: full)
static bool sess_write(pkt_node_t *n, node_sess_t *s, const uint8_t *d, size_t len)
{
	if (len == 0)
		return true;
	if (s->pend_n == 0 && tr_room(n, s) >= len) {
		tr_send(n, s, d, len);
		return true;
	}
	if (s->pend_n + len > sizeof s->pend)
		return false;
	memcpy(s->pend + s->pend_n, d, len);
	s->pend_n = (uint16_t)(s->pend_n + len);
	return true;
}

static void sess_puts(pkt_node_t *n, node_sess_t *s, const char *t)
{
	(void)sess_write(n, s, (const uint8_t *)t, strlen(t));
}

static void prompt(pkt_node_t *n, node_sess_t *s)
{
	char c[10], b[40];
	fmt_addr(c, &n->rt.me);
	text_t t = { b, sizeof b, 0 };
	cat(&t, n->rt.alias.s[0] ? n->rt.alias.s : "NODE");
	cat(&t, ":");
	cat(&t, c);
	cat(&t, "} ");
	sess_puts(n, s, b);
}

static void sess_free(node_sess_t *s)
{
	memset(s, 0, sizeof(*s));
}

static void tr_disconnect(pkt_node_t *n, node_sk_t kind, uint8_t idx)
{
	if (kind == SK_LINK) {
		ax25_link_t *l = link_of(n, idx);
		if (l)
			ax25_link_disconnect(l, n->now);
	} else {
		nr_circ_disconnect(&n->circs, idx, n->now);
	}
}

static node_sess_t *partner(pkt_node_t *n, const node_sess_t *s)
{
	if (s->mode == SM_CMD)
		return NULL;
	return sess_find(n, s->tkind, s->tidx);
}

// The transport of s is gone (or it's finished): tell its partner and free it
static void sess_gone(pkt_node_t *n, node_sess_t *s)
{
	node_sess_t *p = partner(n, s);
	bool was_connecting = s->mode == SM_CONNECTING;
	char t[10];
	memcpy(t, s->target, sizeof t);
	sess_free(s);
	if (!p)
		return;
	if (!p->leg) {
		// p is the one who asked: back to the node's commands, whether the connection had come up or not
		char b[48];
		text_t x = { b, sizeof b, 0 };
		cat(&x, was_connecting ? "*** Failure with " : "*** Disconnected from ");
		cat(&x, p->target[0] ? p->target : t);
		cat(&x, "\r");
		p->mode = SM_CMD;
		sess_puts(n, p, b);
		prompt(n, p);
	} else {
		// p is the far leg: its user has gone, so hang it up
		node_sk_t k = p->kind;
		uint8_t i = p->idx;
		sess_free(p);
		tr_disconnect(n, k, i);
	}
}

// ---- layer 3: interlinks, forwarding ----

static void pending_drop_for(pkt_node_t *n, const ax25l_addr_t *nbr)
{
	// Keep the order of the rest
	node_pending_t keep[NODE_PENDING];
	uint8_t k = 0;
	for (uint8_t i = 0; i < n->pend_n; i++) {
		node_pending_t *p = &n->pend[((unsigned)n->pend_head + i) % NODE_PENDING];
		if (!nr_addr_eq(&p->nbr, nbr))
			keep[k++] = *p;
		else
			n->dropped++;
	}
	for (uint8_t i = 0; i < k; i++)
		n->pend[i] = keep[i];
	n->pend_head = 0;
	n->pend_n = k;
}

static void pending_flush(pkt_node_t *n)
{
	// In order; one neighbour's stuck head must not hold another's, so a blocked neighbour is skipped but keeps its place
	bool blocked[NODE_PENDING] = { false };
	ax25l_addr_t seen[NODE_PENDING];
	uint8_t nseen = 0;
	node_pending_t keep[NODE_PENDING];
	uint8_t k = 0;
	for (uint8_t i = 0; i < n->pend_n; i++) {
		node_pending_t *p = &n->pend[((unsigned)n->pend_head + i) % NODE_PENDING];
		bool skip = false;
		for (uint8_t j = 0; j < nseen; j++)
			skip |= nr_addr_eq(&seen[j], &p->nbr);
		bool sent = false;
		if (!skip) {
			int li = ax25_pool_find(&n->pool, &p->nbr);
			ax25_link_t *l = li >= 0 ? link_of(n, (uint8_t)li) : NULL;
			if (l && ax25_link_msg_room(l) && ax25_link_send_msg(l, p->d, p->n, n->now))
				sent = true;
			else
				seen[nseen++] = p->nbr;	// not now: later ones for the same neighbour wait behind it
		}
		if (!sent)
			keep[k++] = *p;
	}
	(void)blocked;
	for (uint8_t i = 0; i < k; i++)
		n->pend[i] = keep[i];
	n->pend_head = 0;
	n->pend_n = k;
}

static void send_l3_to(pkt_node_t *n, const ax25l_addr_t *nbr, const uint8_t *pkt, size_t len)
{
	if (len > sizeof n->pend[0].d) {
		n->dropped++;
		return;
	}
	if (n->pend_n == NODE_PENDING) {
		n->dropped++;
		return;
	}
	node_pending_t *p = &n->pend[((unsigned)n->pend_head + n->pend_n) % NODE_PENDING];
	p->nbr = *nbr;
	p->at = n->now ? n->now : 1u;
	p->n = (uint16_t)len;
	memcpy(p->d, pkt, len);
	n->pend_n++;
	if (ax25_pool_find(&n->pool, nbr) < 0) {
		int li = ax25_pool_connect(&n->pool, nbr->call, nbr->ssid, NULL, 0, n->now);
		if (li >= 0) {
			n->role[li] = LR_INTERLINK;
			link_of(n, (uint8_t)li)->pid = NR_PID;
		}
	}
	pending_flush(n);
}

// A layer 3 packet to route on: from a neighbour, or ours (layer 4)
static void route_l3(pkt_node_t *n, const uint8_t *pkt, size_t len)
{
	nr_l3_t h;
	if (!nr_l3_read(pkt, len, &h))
		return;
	nr_next_t nx;
	if (!nr_route_next_hop(&n->rt, &h.dest, &nx)) {
		n->no_route++;
		return;
	}
	send_l3_to(n, &nx.nbr->call, pkt, len);
}

// The neighbour's index for a link (made if it isn't in the table yet), or -1
static int nbr_of_link(pkt_node_t *n, uint8_t i)
{
	ax25_link_t *l = link_of(n, i);
	return l ? nr_route_nbr(&n->rt, &l->peer, 0, n->port_quality[0], n->now) : -1;
}

// An L3RTT frame from the link's neighbour: our own probe back, or theirs to reflect
static void l3rtt_in(pkt_node_t *n, uint8_t li, const uint8_t *pkt, size_t len, const nr_l3_t *h)
{
	int idx = nbr_of_link(n, li);
	if (!n->inp3 || idx < 0)
		return;	// not speaking INP3: dropped, as a node that doesn't know it would
	nr_nbr_t *nb = &n->rt.nbr[idx];
	node_inp_t *st = &n->inp[idx];
	if (nr_addr_eq(&h->origin, &n->rt.me)) {
		if (!st->outstanding)
			return;
		st->outstanding = false;
		st->state = INP_YES;
		st->probe_at = (n->now + n->l3rtt_interval_ms) | 1u;
		nr_route_sntt(&n->rt, (uint8_t)idx, n->now - st->sent_at);
		n->probes_back++;
		return;
	}
	nr_l3rtt_flags_t f = nr_l3rtt_flags(pkt, len);
	if (f.inp) {
		nb->inp = true;
		st->state = INP_YES;
		if (!st->outstanding && !nb->inp_up)
			st->probe_at = n->now | 1u;	// it speaks INP: measure it now
	}
	// Reflected at once, unchanged: the same bytes back on the same link
	send_l3_to(n, &link_of(n, li)->peer, pkt, len);
}

static void rip_in(const nr_rip_t *r, void *ctx)
{
	void **c = ctx;
	nr_route_rip(&((pkt_node_t *)c[0])->rt, (uint8_t)(uintptr_t)c[1], r);
}

static void rif_in(pkt_node_t *n, uint8_t li, const uint8_t *d, size_t len)
{
	int idx = nbr_of_link(n, li);
	if (!n->inp3 || idx < 0 || !n->rt.nbr[idx].inp_up)
		return;
	void *c[2] = { n, (void *)(uintptr_t)idx };
	if (nr_rif_parse(d, len, rip_in, c)) {
		n->rifs_in++;
	}
#ifdef PKT_NODE_DEBUG
	else {
		n->dbg_rif_n = (uint8_t)(len < sizeof n->dbg_rif ? len : sizeof n->dbg_rif);
		memcpy(n->dbg_rif, d, n->dbg_rif_n);
	}
#endif
}

static void l3_in(pkt_node_t *n, uint8_t li, const uint8_t *pkt, size_t len)
{
	nr_l3_t h;
	if (!nr_l3_read(pkt, len, &h) || len > NR_L3_LEN + NR_L4_LEN + NR_INFO_MAX)
		return;
	nr_l3_t rtt;
	if (nr_l3rtt_is(pkt, len, &rtt)) {
		l3rtt_in(n, li, pkt, len, &rtt);
		return;
	}
	if (nr_addr_eq(&h.dest, &n->rt.me)) {
		nr_circ_rx(&n->circs, &h.origin, pkt + NR_L3_LEN, len - NR_L3_LEN, n->now);
		return;
	}
	if (h.ttl <= 1u) {
		n->ttl_expired++;
		return;
	}
	uint8_t fwd[NR_L3_LEN + NR_L4_LEN + NR_INFO_MAX];
	memcpy(fwd, pkt, len);
	fwd[14] = (uint8_t)(h.ttl - 1u);
	nr_next_t nx;
	if (!nr_route_next_hop(&n->rt, &h.dest, &nx)) {
		n->no_route++;
#ifdef PKT_NODE_DEBUG
		n->dbg_nr_n = (uint8_t)(len < sizeof n->dbg_nr ? len : sizeof n->dbg_nr);
		memcpy(n->dbg_nr, pkt, n->dbg_nr_n);
#endif
		return;
	}
	n->fwd++;
	send_l3_to(n, &nx.nbr->call, fwd, len);
}

// ---- NODES ----

static void put_ui_addrs(uint8_t *f, const char *dest, const ax25l_addr_t *src)
{
	ax25l_addr_t d;
	(void)ax25l_addr_parse(dest, &d);
	nr_addr_write(f, &d);
	f[6] |= 0x80u;	// a command
	nr_addr_write(f + 7, src);
	f[13] |= 0x01u;	// the last address
}

void pkt_node_send_nodes(pkt_node_t *n, uint32_t now)
{
	size_t cur = 0, l;
	uint8_t info[NR_NODES_MAX];
	uint8_t f[14 + 2 + NR_NODES_MAX];
	n->now = now;
	while ((l = nr_route_nodes(&n->rt, &cur, info)) != 0) {
		put_ui_addrs(f, "NODES", &n->rt.me);
		f[14] = 0x03;	// UI
		f[15] = NR_PID;
		memcpy(f + 16, info, l);
		n->ops->tx(0, f, 16 + l, n->ctx);
		n->nodes_sent++;
	}
}

static bool take_nodes(pkt_node_t *n, uint8_t port, const uint8_t *f, size_t len, uint32_t now)
{
	size_t al = addr_len(f, len);
	if (al < 14 || len < al + 2u)
		return false;
	static const uint8_t NODES[6] = { 'N' << 1, 'O' << 1, 'D' << 1, 'E' << 1, 'S' << 1, ' ' << 1 };
	if (memcmp(f, NODES, 6) != 0 || (f[al] & 0xEFu) != 0x03u || f[al + 1u] != NR_PID)
		return false;
	ax25l_addr_t from;
	if (!nr_addr_read(f + 7, &from))
		return true;
	uint8_t q = n->port_quality[port < NODE_PORTS ? port : 0];
	if (nr_route_hear(&n->rt, &from, port, q, f + al + 2u, len - al - 2u, now))
		n->nodes_heard++;
	return true;
}

// ---- commands ----

static bool is_digits(const char *s)
{
	if (!*s)
		return false;
	for (; *s; s++)
		if (*s < '0' || *s > '9')
			return false;
	return true;
}

static void cmd_nodes(pkt_node_t *n, node_sess_t *s, const char *arg)
{
	char b[512], c[10];
	size_t k = 0;
	if (arg[0]) {
		nr_next_t nx;
		if (!nr_route_find(&n->rt, arg, &nx)) {
			sess_puts(n, s, "No such node\r");
			return;
		}
		const nr_dest_t *d = nx.dest;
		text_t x = { b, sizeof b, 0 };
		fmt_addr(c, &d->call);
		cat(&x, d->alias.s[0] ? d->alias.s : "-");
		cat(&x, ":");
		cat(&x, c);
		cat(&x, "\r");
		for (size_t i = 0; i < NR_ROUTES; i++) {
			if (!d->r[i].used)
				continue;
			fmt_addr(c, &n->rt.nbr[d->r[i].nbr].call);
			cat(&x, " ");
			num(&x, d->r[i].quality);
			cat(&x, " ");
			num(&x, d->r[i].obs);
			cat(&x, " ");
			cat(&x, c);
			cat(&x, "\r");
		}
		(void)sess_write(n, s, (const uint8_t *)b, x.n);
		return;
	}
	size_t col = 0, count = 0;
	for (size_t i = 0; i < NR_MAX_DESTS; i++) {
		const nr_dest_t *d = &n->rt.dest[i];
		if (!d->used || !d->r[0].used)
			continue;
		char e[24];
		fmt_addr(c, &d->call);
		text_t x = { e, sizeof e, 0 };
		cat(&x, d->alias.s[0] ? d->alias.s : "-");
		cat(&x, ":");
		cat(&x, c);
		size_t el = x.n;
		if (k + el + 6 >= sizeof b) {
			memcpy(b + k, "...", 3);
			k += 3;
			break;
		}
		if (col + el + 1 > 72) {
			b[k++] = '\r';
			col = 0;
		}
		memcpy(b + k, e, el);
		k += el;
		b[k++] = ' ';
		col += el + 1;
		count++;
	}
	if (count == 0) {
		memcpy(b, "No nodes\r", 9);
		k = 9;
	} else {
		b[k++] = '\r';
	}
	(void)sess_write(n, s, (const uint8_t *)b, k);
}

static void cmd_ports(pkt_node_t *n, node_sess_t *s)
{
	char b[48];
	text_t x = { b, sizeof b, 0 };
	cat(&x, "1 Radio (");
	num(&x, (unsigned)nr_route_nnbrs(&n->rt));
	cat(&x, " neighbours)\r");
	sess_puts(n, s, b);
}

// The calling user, for a circuit request
static bool user_addr(pkt_node_t *n, const node_sess_t *s, ax25l_addr_t *u)
{
	if (s->kind == SK_LINK) {
		ax25_link_t *l = link_of(n, s->idx);
		if (!l)
			return false;
		*u = l->peer;
		return true;
	}
	if (s->idx < NR_CIRCUITS) {
		*u = n->circs.c[s->idx].user;
		return true;
	}
	return false;
}

// Session s starts connecting to the transport (tk, ti): a session for that end, and s waits
static bool begin(pkt_node_t *n, node_sess_t *s, node_sk_t tk, uint8_t ti, const char *name)
{
	node_sess_t *t = sess_new(n, tk, ti);
	if (!t)
		return false;
	t->mode = SM_CONNECTING;
	t->leg = true;
	t->tkind = s->kind;
	t->tidx = s->idx;
	put_text(t->target, sizeof t->target, name);
	s->mode = SM_CONNECTING;
	s->tkind = tk;
	s->tidx = ti;
	put_text(s->target, sizeof s->target, name);
	return true;
}

static void cmd_connect(pkt_node_t *n, node_sess_t *s, const char *a1, const char *a2)
{
	if (!a1[0]) {
		sess_puts(n, s, "Usage: C <node>  or  C <port> <call>\r");
		return;
	}
	char b[48];
	if (is_digits(a1)) {
		// C <port> <call>: straight out of a port, no NET/ROM
		unsigned port = 0;
		for (const char *d = a1; *d && port < 1000u; d++)
			port = port * 10u + (unsigned)(*d - '0');
		if (port < 1 || port > NODE_PORTS) {
			sess_puts(n, s, "No such port\r");
			return;
		}
		ax25l_addr_t peer;
		if (!a2[0] || !ax25l_addr_parse(a2, &peer)) {
			sess_puts(n, s, "Usage: C <port> <call>\r");
			return;
		}
		if (nr_addr_eq(&peer, &n->rt.me)) {
			sess_puts(n, s, "That is this node\r");
			return;
		}
		int li = ax25_pool_connect(&n->pool, peer.call, peer.ssid, NULL, 0, n->now);
		if (li < 0) {
			sess_puts(n, s, "Busy\r");
			return;
		}
		n->role[li] = LR_OUT;
		char t[10];
		fmt_addr(t, &peer);
		if (!begin(n, s, SK_LINK, (uint8_t)li, t)) {
			ax25_link_abort(link_of(n, (uint8_t)li), n->now);
			n->role[li] = LR_NONE;
			sess_puts(n, s, "Busy\r");
			return;
		}
		text_t x = { b, sizeof b, 0 };
		cat(&x, "Trying ");
		cat(&x, t);
		cat(&x, "...\r");
		sess_puts(n, s, b);
		return;
	}
	// C <node>: through the network
	nr_next_t nx;
	if (!nr_route_find(&n->rt, a1, &nx)) {
		sess_puts(n, s, "No route\r");
		return;
	}
	ax25l_addr_t user;
	if (!user_addr(n, s, &user)) {
		sess_puts(n, s, "Busy\r");
		return;
	}
	int ci = nr_circ_connect(&n->circs, &nx.dest->call, &user, n->now);
	if (ci < 0) {
		sess_puts(n, s, "Busy\r");
		return;
	}
	if (!begin(n, s, SK_CIRC, (uint8_t)ci, a1)) {
		nr_circ_disconnect(&n->circs, (uint8_t)ci, n->now);
		sess_puts(n, s, "Busy\r");
		return;
	}
	text_t x = { b, sizeof b, 0 };
	cat(&x, "Trying ");
	cat(&x, a1);
	cat(&x, "...\r");
	sess_puts(n, s, b);
}

static void run_cmd(pkt_node_t *n, node_sess_t *s, char *line)
{
	char *w[3] = { "", "", "" };
	size_t nw = 0;
	for (char *p = line; *p && nw < 3;) {
		while (*p == ' ')
			p++;
		if (!*p)
			break;
		w[nw++] = p;
		while (*p && *p != ' ')
			p++;
		if (*p)
			*p++ = '\0';
	}
	if (nw == 0)
		return;
	upper(w[0]);
	if (strcmp(w[0], "N") == 0 || strcmp(w[0], "NODES") == 0) {
		cmd_nodes(n, s, w[1]);
	} else if (strcmp(w[0], "P") == 0 || strcmp(w[0], "PORTS") == 0) {
		cmd_ports(n, s);
	} else if (strcmp(w[0], "C") == 0 || strcmp(w[0], "CONNECT") == 0) {
		upper(w[1]);
		upper(w[2]);
		cmd_connect(n, s, w[1], w[2]);
		return;	// no prompt: a connection is starting (or its message has said why not)
	} else if (strcmp(w[0], "B") == 0 || strcmp(w[0], "BYE") == 0) {
		sess_puts(n, s, "73\r");
		s->closing = true;
		return;
	} else {
		sess_puts(n, s, "? N P C B\r");
	}
	if (s->mode == SM_CMD)
		prompt(n, s);
}

// Bytes from the user of session s: false when they can't be taken (a circuit's flow control)
static bool sess_input(pkt_node_t *n, node_sess_t *s, const uint8_t *d, size_t len)
{
	if (s->mode == SM_BRIDGE) {
		node_sess_t *p = partner(n, s);
		if (!p)
			return true;
		if (!sess_write(n, p, d, len)) {
			if (s->kind == SK_CIRC)
				return false;	// the peer will send it again
			n->dropped++;
		}
		return true;
	}
	if (s->mode != SM_CMD || s->closing)
		return true;
	for (size_t i = 0; i < len; i++) {
		uint8_t ch = d[i];
		if (ch == '\r' || ch == '\n') {
			if (s->len) {
				s->line[s->len] = '\0';
				s->len = 0;
				run_cmd(n, s, s->line);
			} else if (ch == '\r') {
				prompt(n, s);
			}
			if (s->mode != SM_CMD || s->closing)
				break;	// what follows belongs to the connection or the goodbye
		} else if ((ch == 0x08 || ch == 0x7F) && s->len) {
			s->len--;
		} else if (ch >= 0x20 && ch < 0x7F && s->len < sizeof s->line - 1u) {
			s->line[s->len++] = (char)ch;
		}
	}
	return true;
}

// ---- callbacks from the links and circuits ----

static void greet(pkt_node_t *n, node_sess_t *s)
{
	if (n->banner)
		sess_puts(n, s, n->banner);
	prompt(n, s);
}

// Two ends are through: both bridge
static void connected(pkt_node_t *n, node_sess_t *t)
{
	node_sess_t *u = sess_find(n, t->tkind, t->tidx);
	if (!u || u->mode != SM_CONNECTING)
		return;
	t->mode = SM_BRIDGE;
	u->mode = SM_BRIDGE;
	char b[40];
	text_t x = { b, sizeof b, 0 };
	cat(&x, "*** Connected to ");
	cat(&x, t->target);
	cat(&x, "\r");
	sess_puts(n, u, b);
}

static void pool_deliver(uint8_t i, uint8_t pid, const uint8_t *d, size_t len, void *ctx)
{
	pkt_node_t *n = ctx;
	if (pid == NR_PID) {
		if (n->role[i] != LR_INTERLINK) {
			node_sess_t *s = sess_find(n, SK_LINK, i);
			if (s)
				sess_free(s);	// it was taken for a user
			n->role[i] = LR_INTERLINK;
			link_of(n, i)->pid = NR_PID;
		}
		if (len > 0 && d[0] == NR_INP3_SIG)
			rif_in(n, i, d, len);
		else
			l3_in(n, i, d, len);
		return;
	}
	node_sess_t *s = sess_find(n, SK_LINK, i);
	if (s)
		(void)sess_input(n, s, d, len);
}

static void pool_event(uint8_t i, ax25_event_t ev, void *ctx)
{
	pkt_node_t *n = ctx;
	ax25_link_t *l = link_of(n, i);
	switch (ev) {
	case AX25_EV_CONNECTED:
		if (n->role[i] == LR_NONE) {
			// Someone connected to us: a neighbour's interlink or a user
			bool known = false;
			for (size_t k = 0; k < NR_MAX_NBRS; k++)
				if (n->rt.nbr[k].used && nr_addr_eq(&n->rt.nbr[k].call, &l->peer))
					known = true;
			if (known) {
				n->role[i] = LR_INTERLINK;
				l->pid = NR_PID;
			} else {
				node_sess_t *s = sess_new(n, SK_LINK, i);
				if (!s) {
					ax25_link_disconnect(l, n->now);
					break;
				}
				n->role[i] = LR_USER;
				s->greet = true;
			}
		} else if (n->role[i] == LR_OUT) {
			node_sess_t *t = sess_find(n, SK_LINK, i);
			if (t)
				connected(n, t);
		}
		if (n->role[i] == LR_INTERLINK && n->inp3) {
			int ni = nbr_of_link(n, i);
			if (ni >= 0 && !n->inp[ni].outstanding)
				n->inp[ni].probe_at = n->now | 1u;
		}
		pending_flush(n);
		break;
	case AX25_EV_DISCONNECTED:
	case AX25_EV_FAILED:
	case AX25_EV_BUSY: {
		node_sess_t *s = sess_find(n, SK_LINK, i);
		if (n->role[i] == LR_INTERLINK) {
			pending_drop_for(n, &l->peer);
			int ni = nr_route_nbr_find(&n->rt, &l->peer, 0);
			if (ni >= 0) {
				nr_route_inp_lost(&n->rt, (uint8_t)ni);
				n->inp[ni].outstanding = false;
				n->inp[ni].probe_at = 0;
			}
		}
		n->role[i] = LR_NONE;
		l->pid = AX25_LINK_PID_NONE;
		if (s)
			sess_gone(n, s);
		break;
	}
	default:
		break;
	}
}

static void pool_send(const uint8_t *f, size_t len, void *ctx)
{
	pkt_node_t *n = ctx;
	n->ops->tx(0, f, len, n->ctx);
}

static void circ_send(const ax25l_addr_t *dest, const uint8_t *pkt, size_t len, void *ctx)
{
	pkt_node_t *n = ctx;
	uint8_t b[NR_L3_LEN + NR_L4_LEN + NR_INFO_MAX];
	if (len > NR_L4_LEN + NR_INFO_MAX)
		return;
	nr_l3_t h = { n->rt.me, *dest, NR_TTL_DEFAULT };
	nr_l3_write(b, &h);
	memcpy(b + NR_L3_LEN, pkt, len);
	route_l3(n, b, NR_L3_LEN + len);
}

static bool circ_deliver(uint8_t c, const uint8_t *d, size_t len, void *ctx)
{
	pkt_node_t *n = ctx;
	node_sess_t *s = sess_find(n, SK_CIRC, c);
	return s ? sess_input(n, s, d, len) : true;
}

static void circ_event(uint8_t c, nr_circ_event_t ev, void *ctx)
{
	pkt_node_t *n = ctx;
	node_sess_t *s = sess_find(n, SK_CIRC, c);
	if (!s)
		return;
	if (ev == NRC_EV_CONNECTED)
		connected(n, s);
	else
		sess_gone(n, s);
}

static bool circ_incoming(uint8_t c, const nr_conreq_t *r, void *ctx)
{
	pkt_node_t *n = ctx;
	(void)r;
	node_sess_t *s = sess_new(n, SK_CIRC, c);
	if (!s)
		return false;
	s->greet = true;	// after our acknowledgement is out
	return true;
}

static const ax25_pool_ops_t POOL_OPS = { pool_send, pool_deliver, pool_event };
static const nr_circ_ops_t CIRC_OPS = { circ_send, circ_deliver, circ_event, circ_incoming };

// ---- the node ----

void pkt_node_init(pkt_node_t *n, const pkt_node_ops_t *ops, void *ctx, const char *call, uint8_t ssid,
		   const char *alias, uint32_t now)
{
	memset(n, 0, sizeof(*n));
	n->ops = ops;
	n->ctx = ctx;
	n->now = now;
	for (size_t i = 0; i < NODE_PORTS; i++)
		n->port_quality[i] = 192;
	n->nodes_first_ms = 5000;
	n->nodes_interval_ms = 1800000;
	n->l3rtt_interval_ms = 300000;
	n->l3rtt_width = 16;
	nr_route_init(&n->rt, call, ssid, alias);
	nr_circ_init(&n->circs, &CIRC_OPS, n, &n->rt.me);
	ax25_pool_init(&n->pool, n->slot, NODE_LINKS, &POOL_OPS, n, call, ssid);
	n->nodes_at = (now + n->nodes_first_ms) | 1u;
}

bool pkt_node_rx(pkt_node_t *n, uint8_t port, const uint8_t *f, size_t len, uint32_t now)
{
	n->now = now;
	if (take_nodes(n, port, f, len, now))
		return true;
	return ax25_pool_rx(&n->pool, f, len, now);
}

// INP3, per neighbour: open its interlink to find out whether it speaks INP3 (and keep it if it does), probe it, reset a
// link that doesn't answer, and send it what has changed
static void inp_tick(pkt_node_t *n, uint32_t now)
{
	if (!n->inp3)
		return;
	for (uint8_t idx = 0; idx < NR_MAX_NBRS; idx++) {
		nr_nbr_t *nb = &n->rt.nbr[idx];
		if (!nb->used)
			continue;
		node_inp_t *st = &n->inp[idx];
		int li = ax25_pool_find(&n->pool, &nb->call);
		ax25_link_t *l = li >= 0 ? link_of(n, (uint8_t)li) : NULL;
		bool up = l && ax25_link_up(l) && n->role[li] == LR_INTERLINK;
		if (!up) {
			if (li < 0 && st->state != INP_NO && (st->dial_at == 0 || due(st->dial_at, now))) {
				int k = ax25_pool_connect(&n->pool, nb->call.call, nb->call.ssid, NULL, 0, now);
				if (k >= 0) {
					n->role[k] = LR_INTERLINK;
					link_of(n, (uint8_t)k)->pid = NR_PID;
					st->probe_dialled = st->state == INP_UNKNOWN;
				}
				st->dial_at = (now + 60000u) | 1u;
			}
			continue;
		}
		if (!st->outstanding && st->probe_at && due(st->probe_at, now) && ax25_link_msg_room(l)) {
			uint8_t b[NR_L3RTT_MAX];
			size_t len = nr_l3rtt_build(b, &n->rt.me, n->l3rtt_width);
			if (ax25_link_send_msg(l, b, len, now)) {
				st->outstanding = true;
				st->sent_at = now;
				st->probe_at = 0;
				n->probes_sent++;
			}
		}
		if (st->outstanding) {
			uint32_t waited = now - st->sent_at;
			if (nb->inp || st->state == INP_YES) {
				if (waited > 180000u)
					ax25_link_disconnect(l, now);	// the paper: no answer in 180 s resets the interlink
			} else if (waited > 30000u) {
				st->state = INP_NO;	// it doesn't reflect: plain NET/ROM
				st->outstanding = false;
				st->dial_at = (now + 3600000u) | 1u;
				if (st->probe_dialled)
					ax25_link_disconnect(l, now);
			}
		}
		if (nb->inp_up && (st->rif_at == 0 || due(st->rif_at, now)) && ax25_link_msg_room(l)) {
			st->rif_at = (now + 1000u) | 1u;
			uint8_t b[NR_RIF_MAX];
			size_t len = nr_route_rif(&n->rt, idx, b, sizeof b);
			if (len && ax25_link_send_msg(l, b, len, now))
				n->rifs_out++;
		}
	}
}

void pkt_node_tick(pkt_node_t *n, uint32_t now)
{
	n->now = now;
	ax25_pool_tick(&n->pool, now);
	nr_circ_tick(&n->circs, now);
	// Sessions: banners, what couldn't be sent yet, goodbyes
	for (size_t i = 0; i < NODE_SESSIONS; i++) {
		node_sess_t *s = &n->sess[i];
		if (s->kind == SK_NONE)
			continue;
		if (s->greet) {
			s->greet = false;
			greet(n, s);
		}
		if (s->pend_n && tr_room(n, s) >= s->pend_n) {
			tr_send(n, s, s->pend, s->pend_n);
			s->pend_n = 0;
		}
		if (s->closing && s->pend_n == 0) {
			if (s->kind == SK_CIRC || ax25_link_idle(link_of(n, s->idx))) {
				node_sk_t k = s->kind;
				uint8_t ix = s->idx;
				s->closing = false;
				tr_disconnect(n, k, ix);
			}
		}
	}
	inp_tick(n, now);
	pending_flush(n);
	// Datagrams that waited too long for their interlink
	while (n->pend_n && (int32_t)(now - n->pend[n->pend_head].at) > (int32_t)PEND_MAX_AGE_MS) {
		n->pend_head = (uint8_t)((n->pend_head + 1u) % NODE_PENDING);
		n->pend_n--;
		n->dropped++;
	}
	if (due(n->nodes_at, now)) {
		nr_route_age(&n->rt);
		pkt_node_send_nodes(n, now);
		n->nodes_at = (now + n->nodes_interval_ms) | 1u;
	}
}
