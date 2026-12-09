// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A station on src/pkt/ax25_link.c behind a KISS-over-TCP server (LinBPQ's KISS TCP client connects to it), driven
// by lines on stdin, for tests/link_bpq.py:
//   connect CALL[-n] [DIGI ...]   accept 0|1   send TEXT (CR added)   disc   quit
// Out on stdout, one line each: "EV CONNECTED|DISCONNECTED|FAILED|BUSY|RESET", "RX <text>", "STATE n", "ERR ..."
//   link_kiss_peer PORT MYCALL[-n]
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "ax25_link.h"

static int cl = -1;
static ax25_link_t lk;

static uint32_t ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}

static void send_cb(const uint8_t *f, size_t n, void *ctx)
{
	(void)ctx;
	uint8_t out[2 * AX25_LINK_FRAME_MAX + 4];
	size_t k = 0;
	out[k++] = 0xC0;
	out[k++] = 0x00;
	for (size_t i = 0; i < n; i++) {
		if (f[i] == 0xC0) {
			out[k++] = 0xDB;
			out[k++] = 0xDC;
		} else if (f[i] == 0xDB) {
			out[k++] = 0xDB;
			out[k++] = 0xDD;
		} else {
			out[k++] = f[i];
		}
	}
	out[k++] = 0xC0;
	if (cl >= 0 && write(cl, out, k) < 0)
		perror("write");
}

static void deliver_cb(const uint8_t *d, size_t n, void *ctx)
{
	(void)ctx;
	printf("RX ");
	for (size_t i = 0; i < n; i++)
		putchar(d[i] == '\r' ? '|' : (d[i] >= 32 && d[i] < 127) ? d[i] : '.');
	putchar('\n');
	fflush(stdout);
}

static void event_cb(ax25_event_t ev, void *ctx)
{
	(void)ctx;
	static const char *const names[] = { "CONNECTED", "DISCONNECTED", "FAILED", "BUSY", "RESET" };
	printf("EV %s\n", names[ev]);
	fflush(stdout);
}

static const ax25_link_ops_t ops = { send_cb, deliver_cb, event_cb };

static void command(char *line)
{
	line[strcspn(line, "\r\n")] = 0;
	if (strncmp(line, "connect ", 8) == 0) {
		ax25l_addr_t peer, digis[AX25_LINK_DIGIS];
		uint8_t nd = 0;
		char *tok = strtok(line + 8, " ");
		if (tok == NULL || !ax25l_addr_parse(tok, &peer)) {
			printf("ERR call\n");
			return;
		}
		while ((tok = strtok(NULL, " ")) != NULL && nd < AX25_LINK_DIGIS)
			if (ax25l_addr_parse(tok, &digis[nd]))
				nd++;
		if (!ax25_link_connect(&lk, peer.call, peer.ssid, digis, nd, ms()))
			printf("ERR busy\n");
	} else if (strncmp(line, "accept ", 7) == 0) {
		lk.accept = line[7] == '1';
	} else if (strncmp(line, "send ", 5) == 0) {
		size_t n = strlen(line + 5);
		line[5 + n] = '\r';
		if (!ax25_link_send(&lk, (uint8_t *)line + 5, n + 1, ms()))
			printf("ERR send\n");
	} else if (strcmp(line, "disc") == 0) {
		ax25_link_disconnect(&lk, ms());
	} else if (strcmp(line, "state") == 0) {
		printf("STATE %d\n", lk.state);
	} else if (strcmp(line, "quit") == 0) {
		exit(0);
	}
	fflush(stdout);
}

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	ax25l_addr_t me;
	if (!ax25l_addr_parse(argv[2], &me))
		return 2;
	ax25_link_init(&lk, &ops, NULL, me.call, me.ssid);
	int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[1])),
				 .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	if (bind(ls, (struct sockaddr *)&a, sizeof a) < 0 || listen(ls, 1) < 0) {
		perror("listen");
		return 1;
	}
	printf("LISTENING\n");
	fflush(stdout);
	uint8_t frame[AX25_LINK_FRAME_MAX + 8];
	size_t fn = 0;
	bool esc = false, in = false;
	char line[512];
	size_t ln = 0;
	for (;;) {
		struct pollfd p[3] = { { 0, POLLIN, 0 }, { ls, POLLIN, 0 }, { cl, POLLIN, 0 } };
		poll(p, cl >= 0 ? 3 : 2, 20);
		if (p[1].revents & POLLIN) {
			int c = accept(ls, NULL, NULL);
			if (c >= 0) {
				if (cl >= 0)
					close(cl);
				cl = c;
				printf("KISS CLIENT\n");
				fflush(stdout);
			}
		}
		if (cl >= 0 && (p[2].revents & (POLLIN | POLLHUP))) {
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
		if (p[0].revents & POLLIN) {
			char c;
			while (read(0, &c, 1) == 1) {
				if (c == '\n' || ln + 1 >= sizeof line) {
					line[ln] = 0;
					command(line);
					ln = 0;
					break;
				}
				line[ln++] = c;
			}
		}
		ax25_link_tick(&lk, ms());
	}
}
