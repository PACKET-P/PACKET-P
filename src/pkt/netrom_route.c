// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The NET/ROM routing table (netrom_route.h)
#include "netrom_route.h"

#include <string.h>

void nr_route_init(nr_table_t *t, const char *call, uint8_t ssid, const char *alias)
{
	memset(t, 0, sizeof(*t));
	(void)ax25l_addr_parse(call, &t->me);
	t->me.ssid = (uint8_t)(ssid & 15u);
	strncpy(t->alias.s, alias, NR_ALIAS_LEN);
	t->min_quality = 10;
	t->obs_init = 6;
	t->obs_min = 4;
	t->prefer_inp3 = true;
	t->hop_limit = 30;
}

static int find_nbr(const nr_table_t *t, const ax25l_addr_t *c, uint8_t port)
{
	for (size_t i = 0; i < NR_MAX_NBRS; i++)
		if (t->nbr[i].used && t->nbr[i].port == port && nr_addr_eq(&t->nbr[i].call, c))
			return (int)i;
	return -1;
}

static int find_dest(const nr_table_t *t, const ax25l_addr_t *c)
{
	for (size_t i = 0; i < NR_MAX_DESTS; i++)
		if (t->dest[i].used && nr_addr_eq(&t->dest[i].call, c))
			return (int)i;
	return -1;
}

// Routes best first: quality, then the fresher
static void sort_routes(nr_dest_t *d)
{
	for (size_t i = 1; i < NR_ROUTES; i++) {
		nr_route_t x = d->r[i];
		size_t j = i;
		while (j > 0 && (!d->r[j - 1].used ||
				 (x.used && (x.quality > d->r[j - 1].quality ||
					     (x.quality == d->r[j - 1].quality && x.obs > d->r[j - 1].obs))))) {
			d->r[j] = d->r[j - 1];
			j--;
		}
		d->r[j] = x;
	}
}

static uint8_t best_q(const nr_dest_t *d)
{
	return d->r[0].used ? d->r[0].quality : 0;
}

static bool has_i3(const nr_table_t *t, size_t di)
{
	for (size_t i = 0; i < NR_I3_ROUTES; i++)
		if (t->i3[i].used && t->i3[i].dest == di)
			return true;
	return false;
}

// How worth keeping a destination is: its quality, and a time route counts for a lot
static unsigned weight(const nr_table_t *t, size_t di)
{
	return best_q(&t->dest[di]) + (has_i3(t, di) ? 100u : 0u);
}

static void forget_dest(nr_table_t *t, size_t di)
{
	for (size_t i = 0; i < NR_I3_ROUTES; i++)
		if (t->i3[i].used && t->i3[i].dest == di)
			memset(&t->i3[i], 0, sizeof t->i3[i]);
	memset(t->sent[di], 0, sizeof t->sent[di]);
	memset(&t->dest[di], 0, sizeof t->dest[di]);
}

// A free destination slot, or the one worth least if w beats it
static int dest_slot(nr_table_t *t, unsigned w)
{
	int worst = -1;
	for (size_t i = 0; i < NR_MAX_DESTS; i++) {
		if (!t->dest[i].used) {
			memset(t->sent[i], 0, sizeof t->sent[i]);
			return (int)i;
		}
		if (worst < 0 || weight(t, i) < weight(t, (size_t)worst))
			worst = (int)i;
	}
	if (worst >= 0 && w > weight(t, (size_t)worst)) {
		forget_dest(t, (size_t)worst);
		return worst;
	}
	return -1;
}

static void set_route(nr_table_t *t, const ax25l_addr_t *dest, const nr_alias_t *alias, uint8_t nbr, uint8_t q)
{
	if (q < t->min_quality)
		return;
	int di = find_dest(t, dest);
	if (di < 0) {
		di = dest_slot(t, q);
		if (di < 0)
			return;
		t->dest[di].used = true;
		t->dest[di].call = *dest;
	}
	nr_dest_t *d = &t->dest[di];
	if (alias->s[0])
		d->alias = *alias;
	// An existing route through the neighbour is updated; else a free slot; else the poorest if this beats it
	int slot = -1;
	for (size_t i = 0; i < NR_ROUTES; i++)
		if (d->r[i].used && d->r[i].nbr == nbr)
			slot = (int)i;
	if (slot < 0)
		for (size_t i = 0; i < NR_ROUTES; i++)
			if (!d->r[i].used) {
				slot = (int)i;
				break;
			}
	if (slot < 0) {
		slot = 0;
		for (size_t i = 1; i < NR_ROUTES; i++)
			if (d->r[i].quality < d->r[slot].quality)
				slot = (int)i;
		if (q <= d->r[slot].quality)
			return;
	}
	d->r[slot].used = true;
	d->r[slot].nbr = nbr;
	d->r[slot].quality = q;
	d->r[slot].obs = t->obs_init;
	sort_routes(d);
}

typedef struct {
	nr_table_t *t;
	uint8_t nbr, nq;
} hear_t;

static void hear_entry(const nr_node_entry_t *e, void *ctx)
{
	hear_t *h = ctx;
	if (nr_addr_eq(&e->dest, &h->t->me) || nr_addr_eq(&e->nbr, &h->t->me))
		return;	// ourselves, or a route that comes back through us
	uint8_t q = (uint8_t)(((unsigned)e->quality * h->nq + 128u) / 256u);
	set_route(h->t, &e->dest, &e->alias, h->nbr, q);
}

static void ignore_entry(const nr_node_entry_t *e, void *ctx)
{
	(void)e;
	(void)ctx;
}

bool nr_route_hear(nr_table_t *t, const ax25l_addr_t *from, uint8_t port, uint8_t link_quality, const uint8_t *info,
		   size_t n, uint32_t now_ms)
{
	nr_alias_t sender;
	if (!nr_nodes_parse(info, n, &sender, ignore_entry, NULL))
		return false;
	if (nr_addr_eq(from, &t->me))
		return true;	// our own broadcast, heard back
	int ni = find_nbr(t, from, port);
	if (ni < 0) {
		for (size_t i = 0; i < NR_MAX_NBRS && ni < 0; i++)
			if (!t->nbr[i].used)
				ni = (int)i;
		if (ni < 0)
			return false;
		t->nbr[ni].used = true;
		t->nbr[ni].call = *from;
		t->nbr[ni].port = port;
	}
	t->nbr[ni].quality = link_quality;
	t->nbr[ni].heard_ms = now_ms;
	// The sender is a destination in its own right, at the link's quality
	set_route(t, from, &sender, (uint8_t)ni, link_quality);
	hear_t h = { t, (uint8_t)ni, link_quality };
	(void)nr_nodes_parse(info, n, NULL, hear_entry, &h);
	return true;
}

void nr_route_age(nr_table_t *t)
{
	for (size_t i = 0; i < NR_MAX_DESTS; i++) {
		nr_dest_t *d = &t->dest[i];
		if (!d->used)
			continue;
		for (size_t k = 0; k < NR_ROUTES; k++) {
			if (!d->r[k].used)
				continue;
			if (d->r[k].obs > 0)
				d->r[k].obs--;
			if (d->r[k].obs == 0)
				memset(&d->r[k], 0, sizeof d->r[k]);
		}
		sort_routes(d);
		if (!d->r[0].used && !has_i3(t, i)) {
			// gone, but a neighbour we told of it is owed the news first
			bool owed = false;
			for (size_t k = 0; k < NR_MAX_NBRS; k++)
				owed |= t->sent[i][k] != 0 && t->sent[i][k] != NR_INP3_HORIZON;
			if (!owed)
				forget_dest(t, i);
		}
	}
	// A neighbour nothing routes through any more
	for (size_t n = 0; n < NR_MAX_NBRS; n++) {
		bool in_use = t->nbr[n].inp_up;
		for (size_t i = 0; i < NR_MAX_DESTS && !in_use; i++)
			for (size_t k = 0; k < NR_ROUTES; k++)
				if (t->dest[i].used && t->dest[i].r[k].used && t->dest[i].r[k].nbr == n)
					in_use = true;
		if (!in_use)
			memset(&t->nbr[n], 0, sizeof t->nbr[n]);
	}
}

uint16_t nr_route_tt(const nr_table_t *t, const nr_i3route_t *r)
{
	unsigned v = r->rt + (t->nbr[r->nbr].sntt_ms + 9u) / 10u;
	if (v < 1u)
		v = 1u;
	return (uint16_t)(v > NR_INP3_HORIZON ? NR_INP3_HORIZON : v);
}

// The lowest-time route to destination di by a neighbour whose probes come back (not through `exclude`, -1 for none):
// its place in i3, or false
static bool best_i3(const nr_table_t *t, size_t di, int exclude, size_t *at)
{
	bool found = false;
	uint16_t bt = 0;
	for (size_t i = 0; i < NR_I3_ROUTES; i++) {
		const nr_i3route_t *r = &t->i3[i];
		if (!r->used || r->dest != di || (int)r->nbr == exclude || !t->nbr[r->nbr].inp_up)
			continue;
		uint16_t tt = nr_route_tt(t, r);
		if (tt >= NR_INP3_HORIZON)
			continue;
		if (!found || tt < bt || (tt == bt && r->hops < t->i3[*at].hops)) {
			found = true;
			bt = tt;
			*at = i;
		}
	}
	return found;
}

bool nr_route_dest_up(const nr_table_t *t, const nr_dest_t *d)
{
	size_t k;
	return d->used && (d->r[0].used || best_i3(t, (size_t)(d - t->dest), -1, &k));
}

static bool fill(const nr_table_t *t, const nr_dest_t *d, nr_next_t *out)
{
	if (!d->used)
		return false;
	size_t k;
	bool by_time = best_i3(t, (size_t)(d - t->dest), -1, &k);
	out->dest = d;
	if (by_time && (t->prefer_inp3 || !d->r[0].used)) {
		out->nbr = &t->nbr[t->i3[k].nbr];
		out->quality = 0;
		out->tt = nr_route_tt(t, &t->i3[k]);
		return true;
	}
	if (!d->r[0].used)
		return false;
	out->nbr = &t->nbr[d->r[0].nbr];
	out->quality = d->r[0].quality;
	out->tt = 0;
	return true;
}

bool nr_route_next_hop(const nr_table_t *t, const ax25l_addr_t *dest, nr_next_t *out)
{
	int i = find_dest(t, dest);
	return i >= 0 && fill(t, &t->dest[i], out);
}

bool nr_route_find(const nr_table_t *t, const char *name, nr_next_t *out)
{
	ax25l_addr_t c;
	if (name[0] != '#' && ax25l_addr_parse(name, &c) && nr_route_next_hop(t, &c, out))
		return true;
	for (size_t i = 0; i < NR_MAX_DESTS; i++) {
		const nr_dest_t *d = &t->dest[i];
		if (!d->used || d->alias.s[0] == 0)
			continue;
		// Aliases match without regard to case
		const char *a = d->alias.s, *b = name;
		while (*a && *b && (*a & ~0x20) == (*b & ~0x20))
			a++, b++;
		if (!*a && !*b && fill(t, d, out))
			return true;
	}
	return false;
}

size_t nr_route_nodes(const nr_table_t *t, size_t *cursor, uint8_t *out)
{
	if (*cursor == (size_t)-1)
		return 0;
	nr_nodes_put_header(out, t->alias.s);
	size_t len = NR_NODES_HDR, count = 0, i = *cursor;
	for (; i < NR_MAX_DESTS && count < NR_NODES_PER_FRAME; i++) {
		const nr_dest_t *d = &t->dest[i];
		if (!d->used || !d->r[0].used || d->r[0].obs < t->obs_min || d->r[0].quality < t->min_quality)
			continue;
		nr_node_entry_t e = { d->call, d->alias, t->nbr[d->r[0].nbr].call, d->r[0].quality };
		nr_nodes_put_entry(out + len, &e);
		len += NR_NODES_ENTRY;
		count++;
	}
	// More to send only if a later slot holds something advertisable
	size_t next = (size_t)-1;
	for (size_t j = i; j < NR_MAX_DESTS; j++)
		if (t->dest[j].used && t->dest[j].r[0].used && t->dest[j].r[0].obs >= t->obs_min &&
		    t->dest[j].r[0].quality >= t->min_quality) {
			next = j;
			break;
		}
	*cursor = next;
	return len;
}

size_t nr_route_ndests(const nr_table_t *t)
{
	size_t c = 0;
	for (size_t i = 0; i < NR_MAX_DESTS; i++)
		c += t->dest[i].used ? 1u : 0u;
	return c;
}

size_t nr_route_nnbrs(const nr_table_t *t)
{
	size_t c = 0;
	for (size_t i = 0; i < NR_MAX_NBRS; i++)
		c += t->nbr[i].used ? 1u : 0u;
	return c;
}

// ---- INP3 ----

int nr_route_nbr_find(const nr_table_t *t, const ax25l_addr_t *call, uint8_t port)
{
	return find_nbr(t, call, port);
}

int nr_route_nbr(nr_table_t *t, const ax25l_addr_t *call, uint8_t port, uint8_t link_quality, uint32_t now_ms)
{
	int ni = find_nbr(t, call, port);
	if (ni < 0) {
		for (size_t i = 0; i < NR_MAX_NBRS && ni < 0; i++)
			if (!t->nbr[i].used)
				ni = (int)i;
		if (ni < 0)
			return -1;
		memset(&t->nbr[ni], 0, sizeof t->nbr[ni]);
		t->nbr[ni].used = true;
		t->nbr[ni].call = *call;
		t->nbr[ni].port = port;
		t->nbr[ni].quality = link_quality;
	}
	t->nbr[ni].heard_ms = now_ms;
	return ni;
}

// A time route to dest via nbr, created or updated; false when there is no room
static bool i3_upsert(nr_table_t *t, const ax25l_addr_t *dest, const nr_alias_t *alias, uint8_t nbr, uint8_t hops,
		      uint16_t rt)
{
	int di = find_dest(t, dest);
	if (di < 0) {
		di = dest_slot(t, 101u);
		if (di < 0)
			return false;
		t->dest[di].used = true;
		t->dest[di].call = *dest;
	}
	if (alias && alias->s[0])
		t->dest[di].alias = *alias;
	size_t free_at = NR_I3_ROUTES;
	for (size_t i = 0; i < NR_I3_ROUTES; i++) {
		nr_i3route_t *r = &t->i3[i];
		if (r->used && r->dest == di && r->nbr == nbr) {
			r->hops = hops;
			r->rt = rt;
			return true;
		}
		if (!r->used && free_at == NR_I3_ROUTES)
			free_at = i;
	}
	if (free_at == NR_I3_ROUTES)
		return false;
	t->i3[free_at] = (nr_i3route_t){ true, (uint8_t)di, nbr, hops, rt };
	return true;
}

static void i3_remove(nr_table_t *t, const ax25l_addr_t *dest, uint8_t nbr)
{
	int di = find_dest(t, dest);
	if (di < 0)
		return;
	for (size_t i = 0; i < NR_I3_ROUTES; i++)
		if (t->i3[i].used && t->i3[i].dest == di && t->i3[i].nbr == nbr)
			memset(&t->i3[i], 0, sizeof t->i3[i]);
}

void nr_route_sntt(nr_table_t *t, uint8_t nbr, uint32_t rtt_ms)
{
	nr_nbr_t *n = &t->nbr[nbr];
	uint32_t sample = rtt_ms / 2u;
	if (sample < 1u)
		sample = 1u;
	if (n->sntt_ms == 0u)
		n->sntt_ms = (uint16_t)(sample * 2u > 59000u ? 59000u : sample * 2u);	// a new link starts high
	else
		n->sntt_ms = (uint16_t)((7u * n->sntt_ms + sample) / 8u);
	if (n->sntt_ms == 0u)
		n->sntt_ms = 1u;
	n->inp_up = true;
	// The neighbour itself, one hop away, at the link's own time
	(void)i3_upsert(t, &n->call, NULL, nbr, 1, 0);
}

void nr_route_rip(nr_table_t *t, uint8_t nbr, const nr_rip_t *rip)
{
	if (!t->nbr[nbr].inp_up || nr_addr_eq(&rip->dest, &t->me))
		return;
	bool self = nr_addr_eq(&rip->dest, &t->nbr[nbr].call);
	uint16_t rt = self ? 0 : rip->tt;	// a neighbour's own RIP: its time is ignored
	uint8_t hops = self ? 1 : rip->hops;
	nr_i3route_t probe = { true, 0, nbr, hops, rt };
	bool gone = !self && (rip->tt >= NR_INP3_HORIZON || rip->hops > t->hop_limit || rip->hops == 0 ||
			      nr_route_tt(t, &probe) >= NR_INP3_HORIZON);
	if (gone) {
		i3_remove(t, &rip->dest, nbr);
		return;
	}
	(void)i3_upsert(t, &rip->dest, &rip->alias, nbr, hops, rt);
}

void nr_route_inp_lost(nr_table_t *t, uint8_t nbr)
{
	for (size_t i = 0; i < NR_I3_ROUTES; i++)
		if (t->i3[i].used && t->i3[i].nbr == nbr)
			memset(&t->i3[i], 0, sizeof t->i3[i]);
	for (size_t d = 0; d < NR_MAX_DESTS; d++)
		t->sent[d][nbr] = 0;
	t->nbr[nbr].inp_up = false;
	t->nbr[nbr].own_sent = false;
}

// How far a time may drift from what the neighbour was told before it is told again: an eighth, and at least 30 ms
static unsigned drift(unsigned told)
{
	unsigned d = told / 8u;
	return d < 3u ? 3u : d;
}

size_t nr_route_rif(nr_table_t *t, uint8_t nbr, uint8_t *out, size_t cap)
{
	if (cap > NR_RIF_MAX)
		cap = NR_RIF_MAX;
	if (!t->nbr[nbr].inp_up || cap < 12u)
		return 0;
	size_t at = 1, n = 0;
	out[0] = NR_INP3_SIG;
	if (!t->nbr[nbr].own_sent) {
		nr_rip_t me = { t->me, 1, 0, t->alias };
		size_t k = nr_rip_put(out, at, cap, &me);
		if (k) {
			at = k;
			n++;
			t->nbr[nbr].own_sent = true;
		}
	}
	for (size_t di = 0; di < NR_MAX_DESTS; di++) {
		const nr_dest_t *d = &t->dest[di];
		if (!d->used || nr_addr_eq(&d->call, &t->nbr[nbr].call))
			continue;
		size_t k;
		unsigned adv = NR_INP3_HORIZON;
		unsigned hops = 0;
		if (best_i3(t, di, nbr, &k)) {	// the best route not through that neighbour: alternate reverse
			unsigned v = nr_route_tt(t, &t->i3[k]) + 1u;	// one step of penalty for the propagation
			hops = (unsigned)t->i3[k].hops + 1u;
			adv = (v >= NR_INP3_HORIZON || hops > t->hop_limit) ? NR_INP3_HORIZON : v;
		}
		unsigned s = t->sent[di][nbr];
		bool first = s == 0u || s == NR_INP3_HORIZON;
		bool send;
		if (adv == NR_INP3_HORIZON)
			send = s != 0u && s != NR_INP3_HORIZON;	// news that it's gone, only if it was told as there
		else if (first)
			send = true;
		else if (adv > s)
			send = adv - s > drift(s);	// slower: negative, told promptly
		else
			send = s - adv > drift(s);	// faster: positive, told when it is worth it
		if (!send)
			continue;
		nr_rip_t r = { d->call, (uint8_t)(adv == NR_INP3_HORIZON ? 255u : hops), (uint16_t)adv, { { 0 } } };
		if (first && adv != NR_INP3_HORIZON)
			r.alias = d->alias;	// the alias goes with the first positive news only
		size_t m = nr_rip_put(out, at, cap, &r);
		if (!m)
			break;	// full: the rest next time
		at = m;
		n++;
		t->sent[di][nbr] = (uint16_t)adv;
	}
	return n ? at : 0;
}
