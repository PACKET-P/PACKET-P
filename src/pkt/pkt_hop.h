// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A node's answer to a command that connects onward ("C GB7PKT-1" at its prompt), for the radio's clients: Mail
// connects through whichever node is near to a BBS that stays the same. The words are BPQ's, XRouter's and the
// pico-node's: "NORTH:GB7NTH} Connected to BBSPKT:GB7PKT-1", "NORTH:GB7NTH} Failure with GB7PKT-1", "*** Busy from ...".
// Portable, no state.
#ifndef PKT_HOP_H
#define PKT_HOP_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef enum {
	PKT_HOP_NONE,		// not an answer (the node's other text)
	PKT_HOP_CONNECTED,
	PKT_HOP_FAILED,		// it said why: *words
	PKT_HOP_NO_ROUTE,	// it doesn't know the station (BPQ then asks for a port to call it on)
} pkt_hop_t;

// l starts with p (p in lower case), whatever l's case
static inline bool pkt_hop_starts(const char *l, const char *p)
{
	for (; *p; l++, p++)
		if ((*l >= 'A' && *l <= 'Z' ? *l + 32 : *l) != *p)
			return false;
	return true;
}

// The line l, no line end. *words: l past the node's "ALIAS:CALL} " or "*** "
static inline pkt_hop_t pkt_hop_reply(const char *l, const char **words)
{
	static const char *const no_route[] = { "downlink connect needs", "no route", "not found", "unknown node" };
	static const char *const failed[] = { "failure", "busy", "refused", "connection refused", "sorry", "invalid",
					      "unknown", "error", "no answer", "aborted", "disconnected", "link failure",
					      "can't", "cannot", "timeout", "timed out" };
	const char *w = strchr(l, '}');
	w = w != NULL ? w + 1 : strncmp(l, "***", 3) == 0 ? l + 3 : l;
	while (*w == ' ')
		w++;
	*words = w;
	if (pkt_hop_starts(w, "connected to"))
		return PKT_HOP_CONNECTED;
	for (size_t i = 0; i < sizeof no_route / sizeof no_route[0]; i++)
		if (pkt_hop_starts(w, no_route[i]))
			return PKT_HOP_NO_ROUTE;
	for (size_t i = 0; i < sizeof failed / sizeof failed[0]; i++)
		if (pkt_hop_starts(w, failed[i]))
			return PKT_HOP_FAILED;
	return PKT_HOP_NONE;
}

#endif
