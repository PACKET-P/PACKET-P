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

// A free destination slot, or the one with the poorest best route if q beats it
static int dest_slot(nr_table_t *t, uint8_t q)
{
	int worst = -1;
	for (size_t i = 0; i < NR_MAX_DESTS; i++) {
		if (!t->dest[i].used)
			return (int)i;
		if (worst < 0 || best_q(&t->dest[i]) < best_q(&t->dest[worst]))
			worst = (int)i;
	}
	if (worst >= 0 && q > best_q(&t->dest[worst])) {
		memset(&t->dest[worst], 0, sizeof t->dest[worst]);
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
		if (!d->r[0].used)
			memset(d, 0, sizeof *d);
	}
	// A neighbour nothing routes through any more
	for (size_t n = 0; n < NR_MAX_NBRS; n++) {
		bool in_use = false;
		for (size_t i = 0; i < NR_MAX_DESTS && !in_use; i++)
			for (size_t k = 0; k < NR_ROUTES; k++)
				if (t->dest[i].used && t->dest[i].r[k].used && t->dest[i].r[k].nbr == n)
					in_use = true;
		if (!in_use)
			memset(&t->nbr[n], 0, sizeof t->nbr[n]);
	}
}

static bool fill(const nr_table_t *t, const nr_dest_t *d, nr_next_t *out)
{
	if (!d->used || !d->r[0].used)
		return false;
	out->dest = d;
	out->nbr = &t->nbr[d->r[0].nbr];
	out->quality = d->r[0].quality;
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
