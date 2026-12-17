// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// NET/ROM on the wire (netrom_wire.h)
#include "netrom_wire.h"

#include <string.h>

bool nr_addr_eq(const ax25l_addr_t *a, const ax25l_addr_t *b)
{
	return a->ssid == b->ssid && strcmp(a->call, b->call) == 0;
}

bool nr_addr_read(const uint8_t *p, ax25l_addr_t *a)
{
	memset(a, 0, sizeof(*a));
	size_t n = 0;
	bool pad = false;
	for (size_t i = 0; i < 6; i++) {
		if (p[i] & 1u)
			return false;	// a shifted character has bit 0 clear
		char c = (char)(p[i] >> 1);
		if (c == ' ') {
			pad = true;
			continue;
		}
		bool alnum = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
		if (pad || !alnum)
			return false;	// a space inside the call, or not a letter or digit
		a->call[n++] = c;
	}
	if (n == 0)
		return false;
	a->ssid = (uint8_t)((p[6] >> 1) & 15u);
	return true;
}

void nr_addr_write(uint8_t *p, const ax25l_addr_t *a)
{
	size_t n = strlen(a->call);
	for (size_t i = 0; i < 6; i++)
		p[i] = (uint8_t)((i < n ? (uint8_t)a->call[i] : (uint8_t)' ') << 1);
	p[6] = (uint8_t)(0x60u | ((a->ssid & 15u) << 1));
}

bool nr_alias_read(const uint8_t *p, nr_alias_t *a)
{
	size_t n = 0;
	bool end = false;
	memset(a, 0, sizeof(*a));
	for (size_t i = 0; i < NR_ALIAS_LEN; i++) {
		uint8_t c = p[i];
		if (c == ' ' || c == 0) {
			end = true;
			continue;
		}
		if (end || c < 0x21u || c > 0x7Eu)
			return false;
		a->s[n++] = (char)c;
	}
	return true;
}

void nr_alias_write(uint8_t *out, const char *alias)
{
	size_t n = strlen(alias);
	for (size_t i = 0; i < NR_ALIAS_LEN; i++)
		out[i] = i < n ? (uint8_t)alias[i] : (uint8_t)' ';
}

bool nr_nodes_parse(const uint8_t *info, size_t n, nr_alias_t *sender,
		    void (*fn)(const nr_node_entry_t *e, void *ctx), void *ctx)
{
	if (n < NR_NODES_HDR || info[0] != NR_NODES_SIG || (n - NR_NODES_HDR) % NR_NODES_ENTRY != 0)
		return false;
	nr_alias_t al;
	if (!nr_alias_read(info + 1, &al))
		return false;
	if (sender)
		*sender = al;
	for (size_t off = NR_NODES_HDR; off + NR_NODES_ENTRY <= n; off += NR_NODES_ENTRY) {
		const uint8_t *e = info + off;
		nr_node_entry_t x;
		if (!nr_addr_read(e, &x.dest) || !nr_alias_read(e + 7, &x.alias) || !nr_addr_read(e + 13, &x.nbr))
			continue;
		x.quality = e[20];
		fn(&x, ctx);
	}
	return true;
}

void nr_nodes_put_header(uint8_t *out, const char *alias)
{
	out[0] = NR_NODES_SIG;
	nr_alias_write(out + 1, alias);
}

void nr_nodes_put_entry(uint8_t *out, const nr_node_entry_t *e)
{
	nr_addr_write(out, &e->dest);
	nr_alias_write(out + 7, e->alias.s);
	nr_addr_write(out + 13, &e->nbr);
	out[20] = e->quality;
}

bool nr_l3_read(const uint8_t *p, size_t n, nr_l3_t *h)
{
	if (n < NR_L3_LEN || !nr_addr_read(p, &h->origin) || !nr_addr_read(p + 7, &h->dest))
		return false;
	h->ttl = p[14];
	return true;
}

void nr_l3_write(uint8_t *out, const nr_l3_t *h)
{
	nr_addr_write(out, &h->origin);
	nr_addr_write(out + 7, &h->dest);
	out[14] = h->ttl;
}

bool nr_l4_read(const uint8_t *p, size_t n, nr_l4_t *h)
{
	if (n < NR_L4_LEN || (p[4] & 0x0Fu) > NR_OP_INFACK)
		return false;
	memcpy(h->b, p, 4);
	h->op = (uint8_t)(p[4] & 0x0Fu);
	h->flags = (uint8_t)(p[4] & 0xF0u);
	return true;
}

void nr_l4_write(uint8_t *out, const nr_l4_t *h)
{
	memcpy(out, h->b, 4);
	out[4] = (uint8_t)((h->op & 0x0Fu) | (h->flags & 0xF0u));
}

bool nr_conreq_read(const uint8_t *p, size_t n, nr_conreq_t *c)
{
	if (n < 15u || !nr_addr_read(p + 1, &c->user) || !nr_addr_read(p + 8, &c->node))
		return false;
	c->window = p[0];
	c->has_timeout = n >= 17u;
	c->timeout_s = c->has_timeout ? (uint16_t)(p[15] | (p[16] << 8)) : 0;
	return true;
}

size_t nr_conreq_write(uint8_t *out, const nr_conreq_t *c)
{
	out[0] = c->window;
	nr_addr_write(out + 1, &c->user);
	nr_addr_write(out + 8, &c->node);
	if (!c->has_timeout)
		return 15;
	out[15] = (uint8_t)(c->timeout_s & 0xFFu);
	out[16] = (uint8_t)(c->timeout_s >> 8);
	return 17;
}
