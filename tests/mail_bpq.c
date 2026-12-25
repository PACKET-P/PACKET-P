// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Interop: the mail client (src/pkt/pkt_mail.c) on the link layer (src/pkt/ax25_link.c), as G0ABC-7 behind a KISS-over-
// TCP server, against LinBPQ's BBS (tests/bpq/mail/bpq32.cfg: the node M0BPQ, its BBS M0BPQ-1). tests/mail_bpq.py
// starts LinBPQ and runs this. Straight to the BBS: list, send a message to ourselves, list, read it, kill it, list,
// leave; then through the node (its CTEXT, "BBS" on the quiet): list and leave. One line per check, PASS/FAIL at the end.
//   mail_bpq PORT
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
#include "pkt_mail.h"

static int cl = -1;
static ax25_link_t lk;
static char heard[4096];		// what came in since the last open
static size_t nheard;
static pkt_mail_t mail;
static int checks, fails;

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

// What the radio's log holds: the link's text, and its events as "*** " lines (aprs_ax25.c l2_event)
static void deliver(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	if (getenv("MAIL_DEBUG") != NULL) {
		printf("RX ");
		for (size_t i = 0; i < n; i++)
			putchar(d[i] == '\r' ? '|' : (d[i] >= 32 && d[i] < 127) ? d[i] : '.');
		putchar('\n');
	}
	for (size_t i = 0; i < n && nheard + 1 < sizeof heard; i++)
		heard[nheard++] = d[i] ? (char)d[i] : ' ';
	heard[nheard] = 0;
	pkt_mail_rx(&mail, d, n, ms());
}

static void event(ax25_event_t ev, void *ctx)
{
	(void)ctx;
	static const char *const what[] = { "CONNECTED to", "DISCONNECTED from", "FAILURE with", "BUSY from", "RESET by" };
	char peer[10], line[48];
	ax25l_addr_text(&lk.peer, peer);
	size_t n = (size_t)sprintf(line, "\r*** %s %s\r", what[ev], peer);
	pkt_mail_rx(&mail, (const uint8_t *)line, n, ms());
}

static const ax25_link_ops_t link_ops = { kiss_send, deliver, event };

static bool m_connect(const char *target, void *ctx)
{
	(void)ctx;
	ax25l_addr_t peer;
	return ax25l_addr_parse(target, &peer) && ax25_link_connect(&lk, peer.call, peer.ssid, NULL, 0, ms());
}
static void m_disconnect(void *ctx) { (void)ctx; ax25_link_disconnect(&lk, ms()); }
static bool m_send(const char *line, void *ctx)
{
	(void)ctx;
	uint8_t b[256];
	size_t n = strlen(line);
	memcpy(b, line, n);
	b[n++] = '\r';
	return ax25_link_send(&lk, b, n, ms());
}
static const pkt_mail_ops_t mail_ops = { m_connect, m_disconnect, m_send };

static int ls;
static uint8_t frame[AX25_LINK_FRAME_MAX + 8];
static size_t fn;
static bool esc, in;

// The KISS port and the timers, for up to t ms or until done() says so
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
		pkt_mail_poll(&mail, lk.state == AX25_CONNECTED || lk.state == AX25_TIMER_RECOVERY, ms());
		if (done != NULL && done())
			return true;
	}
	return false;
}

static bool have_client(void) { return cl >= 0; }
static bool ready(void) { return mail.state == PKT_MAIL_READY || mail.state == PKT_MAIL_FAILED; }
static bool idle(void) { return mail.state == PKT_MAIL_IDLE || mail.state == PKT_MAIL_FAILED; }

static void closed(void)
{
	pkt_mail_close(&mail, ms());
	run(30000, idle);
	if (lk.state != AX25_DISCONNECTED)
		ax25_link_disconnect(&lk, ms());
	run(3000, NULL);
	nheard = 0;
	heard[0] = 0;
}

static int find(const char *subject)
{
	for (int i = 0; i < mail.nlist; i++)
		if (strcmp(mail.list[i].subject, subject) == 0)
			return i;
	return -1;
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	ax25_link_init(&lk, &link_ops, NULL, "G0ABC", 7);
	pkt_mail_init(&mail, &mail_ops, NULL);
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

	// Straight to the BBS: a new user (the name asked for), then LM by itself
	check(pkt_mail_open(&mail, "M0BPQ-1", "", "G0ABC", ms()), "open M0BPQ-1", NULL);
	run(40000, ready);
	run(40000, ready);	// the list follows the prompt
	check(mail.state == PKT_MAIL_READY && mail.listed, "logged in and listed", mail.status);
	const char *subject = "Test from the DM-32";
	check(pkt_mail_send(&mail, "G0ABC", subject, "Line one\nLine two", ms()), "SP G0ABC", NULL);
	run(40000, ready);
	check(mail.state == PKT_MAIL_READY && strncmp(mail.status, "Sent: message ", 14) == 0, "sent", mail.status);
	check(pkt_mail_list(&mail, ms()), "LM", NULL);
	run(40000, ready);
	int at = find(subject);
	char d[96];
	sprintf(d, "%u listed, ours at %d", mail.nlist, at);
	check(at >= 0 && strncmp(mail.list[at].from, "G0ABC", 5) == 0, "our message listed", d);
	uint16_t num = at >= 0 ? mail.list[at].num : 0;
	check(pkt_mail_read(&mail, num, ms()), "R n", NULL);
	run(40000, ready);
	check(mail.read_done && strstr(mail.msg, "Title: Test from the DM-32") != NULL &&
	      strstr(mail.msg, "Line one\nLine two") != NULL && strstr(mail.msg, "[End of") == NULL, "read it", NULL);
	printf("---\n%s---\n", mail.msg);
	check(pkt_mail_kill(&mail, num, ms()), "K n", NULL);
	run(40000, ready);
	check(strstr(mail.status, "illed") != NULL && find(subject) < 0, "killed", mail.status);
	check(pkt_mail_list(&mail, ms()), "LM again", NULL);
	run(40000, ready);
	check(mail.listed && find(subject) < 0, "gone from the BBS's list", mail.status);
	pkt_mail_close(&mail, ms());
	run(30000, idle);
	check(mail.state == PKT_MAIL_IDLE && lk.state == AX25_DISCONNECTED, "B: closed", mail.status);
	run(2000, NULL);

	// Through the node: its CTEXT, quiet, BBS, the prompt, LM
	check(pkt_mail_open(&mail, "M0BPQ", "", "G0ABC", ms()), "open the node M0BPQ", NULL);
	run(40000, ready);
	run(40000, ready);
	check(mail.state == PKT_MAIL_READY && mail.listed, "via the node: the BBS, listed", mail.status);
	pkt_mail_close(&mail, ms());
	run(30000, idle);
	check(mail.state == PKT_MAIL_IDLE, "closed", mail.status);
	if (lk.state != AX25_DISCONNECTED) {	// B leaves the BBS for the node: we close the link
		ax25_link_disconnect(&lk, ms());
		run(10000, NULL);
	}
	closed();

	// Through the node M0BPQ, which has a BBS of its own, to the BBS of a node beyond it (G0FAR-1): first a BBS nobody
	// knows, then G0FAR-1 once the nodes have told each other of it (their NODES broadcasts, a minute apart)
	check(pkt_mail_open(&mail, "Q0XYZ-1", "M0BPQ", "G0ABC", ms()), "through M0BPQ to an unknown BBS", NULL);
	run(60000, ready);
	check(mail.state == PKT_MAIL_FAILED && strstr(mail.status, "no route") != NULL, "no route", mail.status);
	closed();
	for (int i = 0; i < 20; i++) {
		check(pkt_mail_open(&mail, "G0FAR-1", "M0BPQ", "G0ABC", ms()), "through M0BPQ to G0FAR-1", NULL);
		run(100000, ready);
		run(40000, ready);
		if (mail.state != PKT_MAIL_FAILED || strstr(mail.status, "no route") == NULL)
			break;
		closed();
		run(10000, NULL);
	}
	check(mail.state == PKT_MAIL_READY && mail.listed, "through the node: logged in and listed", mail.status);
	check(strstr(heard, "de G0FAR>") != NULL && strstr(heard, "de M0BPQ>") == NULL, "at G0FAR's BBS, not M0BPQ's", NULL);
	check(pkt_mail_send(&mail, "G0ABC", "Through a node", "Hello", ms()), "SP G0ABC", NULL);
	run(60000, ready);
	check(strncmp(mail.status, "Sent: message ", 14) == 0, "sent", mail.status);
	check(pkt_mail_list(&mail, ms()), "LM", NULL);
	run(60000, ready);
	at = find("Through a node");
	check(at >= 0, "listed there", mail.status);
	check(at >= 0 && pkt_mail_read(&mail, mail.list[at].num, ms()), "R n", NULL);
	run(60000, ready);
	check(mail.read_done && strstr(mail.msg, "Hello") != NULL, "read it", NULL);
	pkt_mail_close(&mail, ms());
	run(30000, idle);
	check(mail.state == PKT_MAIL_IDLE && lk.state == AX25_DISCONNECTED, "closed, the link too", mail.status);
	printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
	return fails != 0;
}
