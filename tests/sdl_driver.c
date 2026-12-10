// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Drives src/pkt/ax25_link one ax25sdl golden-trace step at a time (tests/sdl_traces.py, `make sdl-traces`).
// Commands on stdin, one a line:
//   INIT state vs vr va rc k t1 t3 peer_busy      seed the link (state: Disconnected, AwaitingConnection, ...)
//   DL_CONNECT_request | DL_DISCONNECT_request | DL_DATA_request LABEL
//   POP          the I frame queue pops (our link frames queued data on a tick)
//   LMSEIZE      the channel is ours: a pending acknowledgement goes (our T2 runs out)
//   T1 | T3      that timer expires
//   RX TYPE CMD PF NR NS LABEL     a frame from the peer (- for a field not given)
// After each command: FRAME / DL lines for what the link did, then STATE, then END.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ax25_link.h"

static ax25_link_t l;
static uint32_t now = 1000;
static bool we_connect, we_disconnect;

static const char *states[] = { "Disconnected", "AwaitingConnection", "Connected", "TimerRecovery", "AwaitingRelease" };

static void out_frame(const uint8_t *f, size_t n, void *ctx)
{
	(void)ctx;
	size_t a = 0;
	while (a + 7 <= n && !(f[a + 6] & 1))
		a += 7;
	a += 7;
	if (a >= n) {
		printf("FRAME ? 0 0 - -\n");
		return;
	}
	bool cmd = (f[6] & 0x80) && !(f[13] & 0x80);
	uint8_t c = f[a];
	int pf = (c >> 4) & 1;
	if ((c & 1) == 0) {
		printf("FRAME I %d %d %d %d\n", cmd, pf, c >> 5, (c >> 1) & 7);
	} else if ((c & 3) == 1) {
		const char *t = (c & 0x0C) == 0 ? "RR" : (c & 0x0C) == 4 ? "RNR" : (c & 0x0C) == 8 ? "REJ" : "SREJ";
		printf("FRAME %s %d %d %d -\n", t, cmd, pf, c >> 5);
	} else {
		uint8_t u = c & ~0x10u;
		const char *t = u == 0x2F ? "SABM" : u == 0x6F ? "SABME" : u == 0x43 ? "DISC" : u == 0x0F ? "DM" :
				u == 0x63 ? "UA" : u == 0x87 ? "FRMR" : u == 0x03 ? "UI" : "U?";
		printf("FRAME %s %d %d - -\n", t, cmd, pf);
	}
}

static void out_deliver(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	printf("DL DL_DATA_indication %.*s\n", (int)n, (const char *)d);
}

static void out_event(ax25_event_t ev, void *ctx)
{
	(void)ctx;
	switch (ev) {
	case AX25_EV_CONNECTED: printf("DL %s\n", we_connect ? "DL_CONNECT_confirm" : "DL_CONNECT_indication"); break;
	case AX25_EV_DISCONNECTED:
		printf("DL %s\n", we_disconnect ? "DL_DISCONNECT_confirm" : "DL_DISCONNECT_indication");
		break;
	case AX25_EV_FAILED: printf("DL DL_ERROR_indication\nDL DL_DISCONNECT_indication\n"); break;
	case AX25_EV_BUSY: printf("DL DL_DISCONNECT_indication\n"); break;
	case AX25_EV_RESET: printf("DL DL_ERROR_indication\n"); break;	// DL-ERROR (F); CONNECTED follows if frames were lost
	}
}

static const ax25_link_ops_t ops = { out_frame, out_deliver, out_event };

static void put_addr(uint8_t *p, const char *call, uint8_t ssid, bool c, bool last)
{
	size_t i = 0;
	for (; call[i] && i < 6; i++)
		p[i] = (uint8_t)(call[i] << 1);
	for (; i < 6; i++)
		p[i] = ' ' << 1;
	p[6] = (uint8_t)(0x60 | (ssid << 1) | (c ? 0x80 : 0) | (last ? 1 : 0));
}

static void rx(const char *type, int cmd, int pf, int nr, int ns, const char *label)
{
	uint8_t f[300];
	put_addr(f, "TEST", 1, cmd, false);	// command: the destination's C bit set (AX.25 2.0 6.1.2)
	put_addr(f + 7, "PEER", 1, !cmd, true);
	size_t n = 14;
	uint8_t p = pf ? 0x10 : 0;
	if (strcmp(type, "I") == 0) {
		f[n++] = (uint8_t)((nr << 5) | p | (ns << 1));
		f[n++] = 0xF0;
		size_t m = strlen(label);
		memcpy(f + n, label, m);
		n += m;
	} else if (strcmp(type, "RR") == 0 || strcmp(type, "RNR") == 0 || strcmp(type, "REJ") == 0) {
		uint8_t s = type[1] == 'R' ? 0x01 : type[1] == 'N' ? 0x05 : 0x09;
		f[n++] = (uint8_t)((nr << 5) | p | s);
	} else {
		uint8_t u = strcmp(type, "SABM") == 0 ? 0x2F : strcmp(type, "SABME") == 0 ? 0x6F :
			    strcmp(type, "DISC") == 0 ? 0x43 : strcmp(type, "DM") == 0 ? 0x0F :
			    strcmp(type, "UA") == 0 ? 0x63 : 0x87;
		f[n++] = (uint8_t)(u | p);
		if (u == 0x87) {	// FRMR: the rejected control field, V(S)/V(R), the reason
			f[n++] = 0;
			f[n++] = 0;
			f[n++] = 0x01;
		}
	}
	ax25_link_rx(&l, f, n, now);
}

static void state(void)
{
	printf("STATE %s vs=%u vr=%u va=%u rc=%u k=%u t1=%s t3=%s peer_busy=%d reject=%d ack_pending=%d\n",
	       states[l.state], l.vs, l.vr, l.va, l.rc, l.k, l.t1_at ? "running" : "stopped",
	       l.t3_at ? "running" : "stopped", l.peer_busy, l.reject_sent, l.ack_pending);
	printf("END\n");
	fflush(stdout);
}

int main(void)
{
	char line[512];
	ax25_link_init(&l, &ops, NULL, "TEST", 1);
	l.accept = true;
	while (fgets(line, sizeof line, stdin)) {
		char w[8][64] = { { 0 } };
		int nw = sscanf(line, "%63s %63s %63s %63s %63s %63s %63s %63s", w[0], w[1], w[2], w[3], w[4], w[5], w[6],
				w[7]);
		if (nw <= 0)
			continue;
		if (strcmp(w[0], "INIT") == 0) {
			char st[32], t1[16], t3[16];
			unsigned vs, vr, va, rc, k;
			int busy;
			sscanf(line, "INIT %31s %u %u %u %u %u %15s %15s %d", st, &vs, &vr, &va, &rc, &k, t1, t3, &busy);
			ax25_link_init(&l, &ops, NULL, "TEST", 1);
			l.accept = true;
			for (unsigned i = 0; i < 5; i++)
				if (strcmp(st, states[i]) == 0)
					l.state = (ax25_state_t)i;
			if (l.state != AX25_DISCONNECTED) {
				ax25l_addr_parse("PEER-1", &l.peer);
				we_connect = true;
			}
			l.vs = (uint8_t)vs;
			l.vr = (uint8_t)vr;
			l.va = (uint8_t)va;
			l.rc = (uint8_t)rc;
			l.k = (uint8_t)k;
			l.peer_busy = busy != 0;
			for (uint8_t s = (uint8_t)va; s != (uint8_t)vs; s = (uint8_t)((s + 1) & 7)) {
				l.slot_len[s] = 1;	// frames sent and not acknowledged: one byte each
				l.slot[s][0] = (uint8_t)('a' + s);
			}
			l.t1_at = strcmp(t1, "running") == 0 ? now + l.t1_ms : 0;
			l.t3_at = strcmp(t3, "running") == 0 ? now + l.t3_ms : 0;
			state();
			continue;
		}
		if (strcmp(w[0], "DL_CONNECT_request") == 0) {
			we_connect = true;
			we_disconnect = false;
			ax25_link_connect(&l, "PEER", 1, NULL, 0, now);
		} else if (strcmp(w[0], "DL_DISCONNECT_request") == 0) {
			we_disconnect = true;
			ax25_link_disconnect(&l, now);
		} else if (strcmp(w[0], "DL_DATA_request") == 0) {
			if (!ax25_link_send(&l, (const uint8_t *)w[1], strlen(w[1]), now))
				printf("REFUSED\n");
		} else if (strcmp(w[0], "POP") == 0) {
			ax25_link_tick(&l, now);
		} else if (strcmp(w[0], "LMSEIZE") == 0) {
			if (l.t2_at)
				now = l.t2_at;
			ax25_link_tick(&l, now);
		} else if (strcmp(w[0], "T1") == 0 || strcmp(w[0], "T3") == 0) {
			uint32_t at = w[0][1] == '1' ? l.t1_at : l.t3_at;
			if (at == 0)
				printf("NOTE %s not running\n", w[0]);
			else
				now = at;
			ax25_link_tick(&l, now);
		} else if (strcmp(w[0], "RX") == 0) {
			if (strcmp(w[1], "SABM") == 0 || strcmp(w[1], "SABME") == 0)
				we_connect = false;
			if (strcmp(w[1], "DISC") == 0)
				we_disconnect = false;
			rx(w[1], atoi(w[2]), atoi(w[3]), w[4][0] == '-' ? 0 : atoi(w[4]), w[5][0] == '-' ? 0 : atoi(w[5]),
			   w[6][0] == '-' ? "" : w[6]);
		} else {
			printf("NOTE unknown %s\n", w[0]);
		}
		state();
	}
	return 0;
}
