// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS over Bluetooth: the module's lines, the link and the frames (pkt_bt.h)
#include "config.h"
#if CONFIG_PKT_BT	// the whole file (the host tests build it with CONFIG_PKT_BT=1)
#include "pkt_bt.h"
#include <string.h>

// KISS framing, here so the file stands alone (aprs/kiss.h has the same)
#define FEND	0xC0u
#define FESC	0xDBu
#define TFEND	0xDCu
#define TFESC	0xDDu
// The largest frame the TNC hands out: the type byte and AX.25 of 8 digipeaters with 256 bytes of text (aprs/kiss.h's
// KISS_FRAME_MAX is less); every byte escaped and the two FENDs still fit the tunnel's 999
#define FRAME_MAX	400u
#define WIRE_MAX	(2u * FRAME_MAX + 2u)

static bool starts(const char *s, const char *p)
{
	return strncmp(s, p, strlen(p)) == 0;
}

// A line naming p, then '=' or ':'
static bool named(const char *s, const char *p)
{
	size_t k = strlen(p);
	return strncmp(s, p, k) == 0 && (s[k] == '=' || s[k] == ':');
}

static int32_t number(const char *s)
{
	if (*s < '0' || *s > '9') {
		return -1;
	}
	int32_t v = 0;
	while (*s >= '0' && *s <= '9' && v < 100000) {
		v = v * 10 + (*s++ - '0');
	}
	return v;
}

static void send(pkt_bt_t *b, const char *s, size_t n)
{
	b->io->write((const uint8_t *)s, n);
}

static void link_up(pkt_bt_t *b)
{
	if (!b->connected) {
		b->connected = true;
		b->conns++;
		b->send_wait = false;
		pkt_bt_kiss_end();
		pkt_bt_live(true);
	}
}

static void link_down(pkt_bt_t *b)
{
	if (b->connected) {
		b->connected = false;
		pkt_bt_kiss_end();	// a half frame from the central goes
		pkt_bt_live(false);
	}
	b->send_wait = false;
	b->payload = 0;
}

// "+CONN:" and an address: up, unless the address is all zeros
static void conn(pkt_bt_t *b, const char *a)
{
	bool zero = *a != '\0';
	for (; *a != '\0'; a++) {
		if (*a != '0') {
			zero = false;
		}
	}
	if (zero) {
		link_down(b);
	} else {
		link_up(b);
	}
}

// "+DATA:00,<len>": the channel and length; the payload follows
static void tunnel(pkt_bt_t *b, const char *s)
{
	const char *c = strchr(s, ',');
	int32_t len = c != NULL ? number(c + 1) : -1;
	if (len <= 0 || len > (int32_t)PKT_BT_PAYLOAD_MAX) {
		b->junk++;
		return;
	}
	if (c - s == 2) {
		b->chan[0] = s[0];
		b->chan[1] = s[1];
	}
	link_up(b);	// a write is a link, whatever the connection lines said
	b->payload = (uint16_t)len;
}

static void line(pkt_bt_t *b, const char *s)
{
	b->lines++;
	b->present = true;
	if (strcmp(s, "OK") == 0) {
		b->send_wait = false;
	} else if (strcmp(s, "ERR") == 0 || starts(s, "+ERR")) {
		if (b->send_wait) {
			b->send_wait = false;
			b->refused++;
		}
	} else if (strcmp(s, "+READY") == 0) {
		b->readies++;
		link_down(b);
	} else if (named(s, "+VER")) {
		size_t k = strlen(s + 5);
		k = k < PKT_BT_VER_MAX - 1u ? k : PKT_BT_VER_MAX - 1u;
		memcpy(b->ver, s + 5, k);
		b->ver[k] = '\0';
	} else if (named(s, "+CONN")) {
		conn(b, s + 6);
	} else if (named(s, "+DISC")) {
		link_down(b);
	} else if (starts(s, "+DATA:") || starts(s, "+ADATA:")) {
		tunnel(b, strchr(s, ':') + 1);
	}
}

void pkt_bt_bytes(pkt_bt_t *b, const uint8_t *buf, size_t n, uint32_t now_ms)
{
	size_t i = 0;
	while (i < n) {
		if (b->payload != 0) {
			size_t k = n - i < b->payload ? n - i : b->payload;
			if (b->connected) {
				b->frames_in += (uint32_t)pkt_bt_kiss_in(buf + i, k, now_ms);
			}
			b->bytes_in += (uint32_t)k;
			b->payload = (uint16_t)(b->payload - k);
			i += k;
			continue;
		}
		uint8_t c = buf[i++];
		if (b->n == 0 && c != '+' && c != 'O' && c != 'E') {
			if (c != '\r' && c != '\n') {
				b->junk++;
			}
			continue;
		}
		if (c == '\n') {
			if (b->n > PKT_BT_LINE_MAX) {
				b->junk++;
			} else {
				uint16_t k = b->n < PKT_BT_LINE_KEEP ? b->n : (uint16_t)(PKT_BT_LINE_KEEP - 1u);
				if (k > 0 && b->line[k - 1u] == '\r') {
					k--;
				}
				b->line[k] = '\0';
				b->n = 0;
				line(b, b->line);
			}
			b->n = 0;
			continue;
		}
		if (b->n < PKT_BT_LINE_KEEP) {
			b->line[b->n] = (char)c;
		}
		if (b->n <= PKT_BT_LINE_MAX) {
			b->n++;
		}
	}
}

// One frame from the TNC to the central: KISS encoded, in one send
static void frame_out(pkt_bt_t *b, uint32_t now_ms)
{
	static uint8_t f[FRAME_MAX];
	static uint8_t w[WIRE_MAX];
	size_t n = pkt_bt_frame_take(f, sizeof(f));
	if (n == 0) {
		return;
	}
	size_t k = 0;
	w[k++] = FEND;
	for (size_t i = 0; i < n; i++) {
		if (f[i] == FEND || f[i] == FESC) {
			w[k++] = FESC;
			w[k++] = f[i] == FEND ? TFEND : TFESC;
		} else {
			w[k++] = f[i];
		}
	}
	w[k++] = FEND;
	if (k > PKT_BT_PAYLOAD_MAX) {
		b->dropped++;
		return;
	}
	char h[20] = "AT+DATA=";
	size_t m = 8;
	h[m++] = b->chan[0];
	h[m++] = b->chan[1];
	h[m++] = ',';
	h[m++] = (char)('0' + k / 100u);
	h[m++] = (char)('0' + k / 10u % 10u);
	h[m++] = (char)('0' + k % 10u);
	h[m++] = '\r';
	h[m++] = '\n';
	send(b, h, m);
	b->io->write(w, k);
	b->bytes_out += (uint32_t)k;
	b->frames_out++;
	b->send_wait = true;
	b->send_ms = now_ms;
}

void pkt_bt_init(pkt_bt_t *b, const pkt_bt_io_t *io)
{
	memset(b, 0, sizeof(*b));
	b->io = io;
	b->chan[0] = '0';
	b->chan[1] = '0';
	b->state = PKT_BT_OFF;
}

static void go(pkt_bt_t *b, pkt_bt_state_t st, uint32_t now_ms)
{
	b->state = (uint8_t)st;
	b->t = now_ms;
	b->probes = 0;
}

void pkt_bt_poll(pkt_bt_t *b, bool want, uint32_t now_ms)
{
	uint8_t buf[64];
	size_t n;

	if (b->io == NULL) {
		return;
	}
	if (!want) {
		if (b->state != PKT_BT_OFF) {
			link_down(b);
			b->io->supply(false);
			go(b, PKT_BT_OFF, now_ms);
		}
		return;
	}
	if (b->state == PKT_BT_OFF) {
		if (!b->started) {
			b->io->start();
			b->started = true;
		}
		while (b->io->read(buf, sizeof(buf)) > 0) {
			// what came before the supply went off: not this module start's
		}
		b->present = false;
		b->n = 0;
		b->payload = 0;
		b->io->supply(true);
		go(b, PKT_BT_BOOT, now_ms);
	}
	while ((n = b->io->read(buf, sizeof(buf))) > 0) {
		pkt_bt_bytes(b, buf, n, now_ms);
	}
	switch ((pkt_bt_state_t)b->state) {
	case PKT_BT_BOOT:
		if (b->present) {
			go(b, PKT_BT_ON, now_ms);
			send(b, "AT+VER?\r\n", 9);
		} else if (now_ms - b->t >= PKT_BT_BOOT_MS) {
			go(b, PKT_BT_PROBE, now_ms - PKT_BT_PROBE_MS);	// the first probe at once
			goto probe;
		}
		break;
	case PKT_BT_PROBE:
	probe:
		if (b->present) {
			go(b, PKT_BT_ON, now_ms);
		} else if (now_ms - b->t >= PKT_BT_PROBE_MS) {
			if (b->probes >= PKT_BT_PROBES) {
				b->io->supply(false);		// no module on this radio
				go(b, PKT_BT_ABSENT, now_ms);
			} else {
				b->probes++;
				b->t = now_ms;
				send(b, "AT+VER?\r\n", 9);
			}
		}
		break;
	case PKT_BT_ON:
		if (b->send_wait && now_ms - b->send_ms >= PKT_BT_SEND_MS) {
			b->send_wait = false;
			b->timeouts++;
		}
		while (b->connected && !b->send_wait && b->payload == 0) {
			uint32_t before = b->frames_out + b->dropped;
			frame_out(b, now_ms);
			if (b->frames_out + b->dropped == before) {
				break;		// nothing waiting
			}
		}
		break;
	case PKT_BT_OFF:
	case PKT_BT_ABSENT:
		break;
	}
}

#endif	// CONFIG_PKT_BT
