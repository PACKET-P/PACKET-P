// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Interop: the WhatsPac client (src/pkt/pkt_wps.c) on the link layer (src/pkt/ax25_link.c), as G0ABC-7 behind a
// KISS-over-TCP server, against a real WPS behind LinBPQ (tests/bpq/wps/bpq32.cfg: the node M0BPQ, its application
// WPS). tests/wps_bpq.py starts WPS and LinBPQ and runs this. Through the node: log in (a new user), the channel list,
// WPS's time; subscribe to a channel and post to it; a message to ourselves (WPS hands it straight back), one with
// characters past ASCII, a long one that goes compressed; leave. Then again with what the first session left in the
// baseline and a compressed connect object: nothing new comes back. One line per check, PASS/FAIL at the end.
//   wps_bpq PORT
#define _POSIX_C_SOURCE 200809L
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "ax25_link.h"
#include "pkt_wps.h"

static int cl = -1;
static ax25_link_t lk;
static pkt_wps_t w;
static int checks, fails;

static struct {
	int ev[32];
	pkt_wps_ev_t last[32];
	int64_t time_s, off;
	char msg[PKT_WPS_TEXT];
	bool got_long;
} seen;

static uint32_t ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}

static void check(int ok, const char *what, const char *detail)
{
	checks++;
	fails += !ok;
	printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what, detail ? ": " : "", detail ? detail : "");
	fflush(stdout);
}

static void kiss_send(const uint8_t *f, size_t n, void *ctx)
{
	(void)ctx;
	uint8_t out[2 * AX25_LINK_FRAME_MAX + 4];
	size_t k = 0;
	out[k++] = 0xC0;
	out[k++] = 0x00;
	for (size_t i = 0; i < n; i++) {
		if (f[i] == 0xC0 || f[i] == 0xDB) {
			out[k++] = 0xDB;
			out[k++] = f[i] == 0xC0 ? 0xDC : 0xDD;
		} else {
			out[k++] = f[i];
		}
	}
	out[k++] = 0xC0;
	if (cl >= 0 && write(cl, out, k) < 0)
		perror("write");
}

static void deliver(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	if (getenv("WPS_DEBUG") != NULL) {
		printf("RX ");
		for (size_t i = 0; i < n; i++)
			putchar(d[i] == '\r' ? '|' : (d[i] >= 32 && d[i] < 127) ? d[i] : '.');
		putchar('\n');
	}
	pkt_wps_rx(&w, d, n, ms());
}

static void event(ax25_event_t ev, void *ctx)
{
	(void)ev;
	(void)ctx;
}

static const ax25_link_ops_t link_ops = { kiss_send, deliver, event };

static bool w_connect(const char *target, void *ctx)
{
	(void)ctx;
	ax25l_addr_t peer;
	return ax25l_addr_parse(target, &peer) && ax25_link_connect(&lk, peer.call, peer.ssid, NULL, 0, ms());
}
static void w_disconnect(void *ctx) { (void)ctx; ax25_link_disconnect(&lk, ms()); }
static size_t connect_len;	// the compressed connect object's framed length

static bool w_send(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	if (d[0] == 0xC3 && connect_len == 0)
		connect_len = n;
	if (getenv("WPS_DEBUG") != NULL)
		printf("TX %zu B%s\n", n, d[0] == 0xC3 ? " (compressed)" : "");
	return ax25_link_send(&lk, d, n, ms());
}
static void w_event(const pkt_wps_ev_t *e, void *ctx)
{
	(void)ctx;
	seen.ev[e->type]++;
	seen.last[e->type] = *e;
	if (e->type == PKT_WPS_EV_TIME) {	// WPS's time against ours, now
		seen.time_s = e->ts;
		seen.off = e->ts + (int64_t)((ms() - e->at_ms) / 1000u) - (int64_t)time(NULL);
	}
	if (e->type == PKT_WPS_EV_MESSAGE && strcmp(e->from, "G0ABC") == 0) {
		if (strncmp(e->text, "Long ", 5) == 0)
			seen.got_long = true;
		else
			strcpy(seen.msg, e->text);
	}
	if (e->type == PKT_WPS_EV_STATE && getenv("WPS_DEBUG") != NULL)
		printf("STATE %s\n", e->text);
}
static const pkt_wps_ops_t wps_ops = { w_connect, w_disconnect, w_send, w_event };

static int ls;
static uint8_t frame[AX25_LINK_FRAME_MAX + 8];
static size_t fn;
static bool esc, in;

static bool run(uint32_t t, bool (*done)(void))
{
	uint32_t end = ms() + t;
	while ((int32_t)(ms() - end) < 0) {
		struct pollfd p[2] = { { ls, POLLIN, 0 }, { cl, POLLIN, 0 } };
		poll(p, cl >= 0 ? 2 : 1, 20);
		if (p[0].revents & POLLIN) {
			int c = accept(ls, NULL, NULL);
			if (c >= 0) {
				if (cl >= 0)
					close(cl);
				cl = c;
			}
		}
		if (cl >= 0 && (p[1].revents & (POLLIN | POLLHUP))) {
			uint8_t buf[1024];
			ssize_t n = read(cl, buf, sizeof buf);
			if (n <= 0) {
				close(cl);
				cl = -1;
			}
			for (ssize_t i = 0; i < n; i++) {
				uint8_t b = buf[i];
				if (b == 0xC0) {
					if (in && fn > 1 && (frame[0] & 0x0F) == 0)
						ax25_link_rx(&lk, frame + 1, fn - 1, ms());
					in = true;
					fn = 0;
					esc = false;
				} else if (in && fn < sizeof frame) {
					if (esc) {
						frame[fn++] = b == 0xDC ? 0xC0 : b == 0xDD ? 0xDB : b;
						esc = false;
					} else if (b == 0xDB) {
						esc = true;
					} else {
						frame[fn++] = b;
					}
				}
			}
		}
		ax25_link_tick(&lk, ms());
		pkt_wps_poll(&w, lk.state == AX25_CONNECTED || lk.state == AX25_TIMER_RECOVERY, ms());
		if (done != NULL && done())
			return true;
	}
	return false;
}

static bool have_client(void) { return cl >= 0; }
static bool live(void) { return w.state == PKT_WPS_LIVE || w.state == PKT_WPS_FAILED; }
static bool idle(void) { return w.state == PKT_WPS_IDLE || w.state == PKT_WPS_FAILED; }
static bool subscribed(void) { return seen.ev[PKT_WPS_EV_SUBSCRIBED] != 0; }
static bool post_acked(void) { return seen.ev[PKT_WPS_EV_POST_ACK] != 0; }
static bool msg_back(void) { return seen.msg[0] != 0 && seen.ev[PKT_WPS_EV_MSG_ACK] != 0; }
static bool long_back(void) { return seen.got_long && seen.ev[PKT_WPS_EV_MSG_ACK] >= 2; }

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	ax25_link_init(&lk, &link_ops, NULL, "G0ABC", 7);
	pkt_wps_init(&w, &wps_ops, NULL);
	w.learn_time = true;
	ls = socket(AF_INET, SOCK_STREAM, 0);
	int one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[1])),
				 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	if (bind(ls, (struct sockaddr *)&a, sizeof a) < 0 || listen(ls, 1) < 0) {
		perror("listen");
		return 1;
	}
	printf("LISTENING\n");
	fflush(stdout);
	check(run(30000, have_client), "LinBPQ's KISS TCP port connected", NULL);
	run(2000, NULL);
	char d[160];

	// Through the node: its CTEXT, "WPS", the connect object, the catch-up
	pkt_wps_base_t base = { 0 };
	check(pkt_wps_open(&w, "M0BPQ", "WPS", "G0ABC-7", "Radio", &base, ms()), "open M0BPQ, WPS", NULL);
	run(60000, live);
	check(w.state == PKT_WPS_LIVE, "logged in and caught up", w.status);
	sprintf(d, "new user %d, %d channels (list at %lld)", seen.last[PKT_WPS_EV_CONNECTED].flag,
		seen.ev[PKT_WPS_EV_CHANNEL], (long long)w.base.lcts);
	check(seen.ev[PKT_WPS_EV_CONNECTED] == 1 && seen.last[PKT_WPS_EV_CONNECTED].flag &&
	      seen.ev[PKT_WPS_EV_CHANNEL] == 15 && w.base.lcts > 0, "WPS's welcome and channel list", d);
	int64_t off = seen.off;
	sprintf(d, "WPS's time %lld, ours %+lld s", (long long)seen.time_s, (long long)off);
	check(seen.time_s != 0 && off >= -2 && off <= 1, "WPS's time from our own enquiry, to a second or two", d);

	// A channel: subscribe, post
	check(pkt_wps_subscribe(&w, 1, true, 0), "subscribe to 1", NULL);
	run(30000, subscribed);
	check(seen.last[PKT_WPS_EV_SUBSCRIBED].cid == 1 && seen.last[PKT_WPS_EV_SUBSCRIBED].flag, "subscribed", NULL);
	int64_t now_ms = (int64_t)time(NULL) * 1000;
	check(pkt_wps_post(&w, 1, "Post from the DM-32", now_ms, 0, NULL), "post", NULL);
	run(30000, post_acked);
	sprintf(d, "ours %lld, WPS's %lld", (long long)seen.last[PKT_WPS_EV_POST_ACK].ts,
		(long long)seen.last[PKT_WPS_EV_POST_ACK].ts2);
	check(seen.last[PKT_WPS_EV_POST_ACK].ts == now_ms, "post acknowledged", d);

	// Messages to ourselves: WPS acknowledges them and, as we're connected, hands them straight back
	const char *txt = "Caf\xc3\xa9 at 7? \xe2\x98\x95 73 \xf0\x9f\x93\xbb";
	check(pkt_wps_message(&w, "G0ABC", txt, (int64_t)time(NULL), NULL), "message with characters past ASCII", NULL);
	run(30000, msg_back);
	check(strcmp(seen.msg, txt) == 0, "acknowledged and back unchanged", seen.msg);
	char longtxt[512];
	strcpy(longtxt, "Long ");
	for (int i = 0; i < 9; i++)
		strcat(longtxt, "the quick brown fox jumps over the lazy dog ");
	check(pkt_wps_message(&w, "G0ABC", longtxt, (int64_t)time(NULL) + 1, NULL) && w.st.sent_compressed == 0,
	      "a long message, sent plain (several I frames)", NULL);
	run(30000, long_back);
	check(seen.got_long, "WPS took it and sent it back", NULL);
	check(pkt_wps_keepalive(&w), "keep-alive", NULL);
	run(3000, NULL);
	sprintf(d, "%u frames in (%u compressed, largest %u B), %u out (%u compressed), %u bad", w.st.frames,
		w.st.compressed, w.st.json_max, w.st.sent, w.st.sent_compressed, w.st.bad);
	check(w.st.bad == 0 && w.st.oversize == 0, "frames", d);
	pkt_wps_base_t kept = w.base;
	pkt_wps_close(&w, ms());
	run(30000, idle);
	check(w.state == PKT_WPS_IDLE && lk.state == AX25_DISCONNECTED, "left", w.status);
	run(2000, NULL);

	// Again with what we hold: the connect object goes compressed (eight channels), nothing new comes back
	memset(&seen, 0, sizeof seen);
	for (int32_t c = 2; kept.nch < PKT_WPS_CHANNELS; c++) {
		kept.ch[kept.nch].cid = c + 1;
		kept.ch[kept.nch].lp = now_ms;
		kept.nch++;
	}
	// ... and, with compress on, the connect object as whatspyc would send it: our zlib, base64, C3 83 C2 80. The link
	// is idle, so its I frames start with the frame: where PACLEN's boundaries fall says whether WPS can take it
	w.compress = true;
	uint32_t z0 = w.st.sent_compressed;
	connect_len = 0;
	check(pkt_wps_open(&w, "M0BPQ", "WPS", "G0ABC-7", "Radio", &kept, ms()), "open again with the baseline", NULL);
	run(60000, live);
	bool clear = true;
	for (size_t b = AX25_LINK_PACLEN_MAX; b < connect_len; b += AX25_LINK_PACLEN_MAX)
		clear = clear && b != 1 && b != 3 && b != connect_len - 5 && b != connect_len - 3;
	sprintf(d, "%zu B framed, the delimiters %s the 128-byte boundaries", connect_len, clear ? "clear of" : "SPLIT by");
	check(w.state == PKT_WPS_LIVE && w.st.sent_compressed == z0 + 1, "compressed connect object taken", d);
	w.compress = false;
	sprintf(d, "%d new messages, %d new posts, %d messages, %d posts, channel list %d",
		seen.last[PKT_WPS_EV_CONNECTED].n1, seen.last[PKT_WPS_EV_CONNECTED].n2, seen.ev[PKT_WPS_EV_MESSAGE],
		seen.ev[PKT_WPS_EV_POST], seen.ev[PKT_WPS_EV_CHANNEL]);
	check(seen.ev[PKT_WPS_EV_CONNECTED] == 1 && seen.ev[PKT_WPS_EV_MESSAGE] == 0 && seen.ev[PKT_WPS_EV_CHANNEL] == 0,
	      "nothing new: the baseline worked", d);
	pkt_wps_close(&w, ms());
	run(30000, idle);
	check(w.state == PKT_WPS_IDLE, "left", w.status);
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
