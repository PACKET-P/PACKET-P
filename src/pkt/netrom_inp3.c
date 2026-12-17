// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// INP3 on the wire (netrom_inp3.h)
#include "netrom_inp3.h"

#include <string.h>

size_t nr_l3rtt_build(uint8_t *out, const ax25l_addr_t *me, size_t width)
{
	ax25l_addr_t dest;
	(void)ax25l_addr_parse("L3RTT", &dest);
	nr_l3_t h = { *me, dest, NR_L3RTT_TTL };
	nr_l3_write(out, &h);
	nr_l4_t l4 = { { 0, 0, 0, 0 }, NR_L3RTT_OP, 0 };
	nr_l4_write(out + NR_L3_LEN, &l4);
	if (width < 2)
		width = 2;
	if (width > 64)
		width = 64;
	uint8_t *t = out + NR_L3_LEN + NR_L4_LEN;
	t[0] = '$';
	t[1] = 'N';
	memset(t + 2, ' ', width - 2);
	return NR_L3_LEN + NR_L4_LEN + width;
}

bool nr_l3rtt_is(const uint8_t *pkt, size_t n, nr_l3_t *h)
{
	static const uint8_t L3RTT[6] = { 'L' << 1, '3' << 1, 'R' << 1, 'T' << 1, 'T' << 1, ' ' << 1 };
	if (n < NR_L3_LEN + NR_L4_LEN || memcmp(pkt + 7, L3RTT, 6) != 0)
		return false;	// the destination says what it is; the opcode varies (ours is 2, LinBPQ's is 5)
	return nr_l3_read(pkt, n, h);
}

nr_l3rtt_flags_t nr_l3rtt_flags(const uint8_t *pkt, size_t n)
{
	nr_l3rtt_flags_t f = { false, false };
	for (size_t i = NR_L3_LEN + NR_L4_LEN; i + 1 < n; i++) {
		if (pkt[i] != '$')
			continue;
		if (pkt[i + 1] == 'N')
			f.inp = true;
		else if (pkt[i + 1] == 'I' && i + 2 < n && pkt[i + 2] == '4')
			f.ipv4 = true;
	}
	return f;
}

// One RIP at p (n bytes left): its length, or 0 if it isn't well formed. r is filled when not NULL
static size_t rip_read(const uint8_t *p, size_t n, nr_rip_t *r)
{
	if (n < 11)
		return 0;
	nr_rip_t x;
	memset(&x, 0, sizeof x);
	if (!nr_addr_read(p, &x.dest))
		return 0;
	x.hops = p[7];
	x.tt = (uint16_t)((p[8] << 8) | p[9]);
	size_t k = 10;
	while (k < n && p[k] != 0) {
		size_t len = p[k];
		if (len < 2 || k + len > n)
			return 0;
		if (p[k + 1] == 0 && len > 2) {	// the alias: ASCII, up to 6 characters
			size_t al = len - 2 < NR_ALIAS_LEN ? len - 2 : NR_ALIAS_LEN;
			uint8_t buf[NR_ALIAS_LEN];
			memset(buf, ' ', sizeof buf);
			memcpy(buf, p + k + 2, al);
			if (!nr_alias_read(buf, &x.alias))
				memset(&x.alias, 0, sizeof x.alias);
		}
		k += len;	// any other type is skipped
	}
	if (k >= n)
		return 0;	// no end-of-packet byte
	if (r)
		*r = x;
	return k + 1;
}

bool nr_rif_parse(const uint8_t *p, size_t n, void (*fn)(const nr_rip_t *r, void *ctx), void *ctx)
{
	if (n < 12 || p[0] != NR_INP3_SIG)
		return false;
	for (size_t at = 1; at < n;) {	// first, that all of it is well formed
		size_t l = rip_read(p + at, n - at, NULL);
		if (l == 0)
			return false;
		at += l;
	}
	for (size_t at = 1; at < n;) {
		nr_rip_t r;
		size_t l = rip_read(p + at, n - at, &r);
		fn(&r, ctx);
		at += l;
	}
	return true;
}

size_t nr_rip_put(uint8_t *out, size_t at, size_t cap, const nr_rip_t *r)
{
	size_t al = strlen(r->alias.s);
	size_t need = 7 + 1 + 2 + (al ? 2 + al : 0) + 1;
	if (at + need > cap)
		return 0;
	uint8_t *p = out + at;
	nr_addr_write(p, &r->dest);
	p[7] = r->hops;
	p[8] = (uint8_t)(r->tt >> 8);
	p[9] = (uint8_t)(r->tt & 0xFFu);
	size_t k = 10;
	if (al) {
		p[k++] = (uint8_t)(2 + al);
		p[k++] = 0;
		memcpy(p + k, r->alias.s, al);
		k += al;
	}
	p[k++] = 0;
	return at + k;
}
