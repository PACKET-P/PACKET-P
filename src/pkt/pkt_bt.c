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

// The last send's bytes, for its retries (one module, one instance)
static uint8_t again[WIRE_MAX];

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

static void kiss_on(pkt_bt_t *b, bool from_term)
{
	b->sess = PKT_BT_SESS_KISS;
	b->from_term = from_term;
	pkt_bt_kiss_end();
	pkt_bt_live(true);
}

static void term_on(pkt_bt_t *b)
{
	b->sess = PKT_BT_SESS_TERM;
	b->terms++;
}

// The session ends (the peer went, or the setting changed): KISS's half frame and liveness, the terminal
static void sess_end(pkt_bt_t *b)
{
	if (b->sess == PKT_BT_SESS_KISS) {
		pkt_bt_kiss_end();	// a half frame from the peer goes
		pkt_bt_live(false);
	} else if (b->sess == PKT_BT_SESS_TERM) {
		pkt_bt_term_end();
	}
	b->sess = PKT_BT_SESS_NONE;
	b->from_term = false;
	b->typed_n = 0;
}

static void link_up(pkt_bt_t *b)
{
	if (!b->connected) {
		b->connected = true;
		b->conns++;
		b->send_wait = false;
		b->via = PKT_BT_VIA_NONE;
		b->guess = PKT_BT_VIA_BLE;
		if (b->want == PKT_BT_WANT_KISS) {
			kiss_on(b, false);	// an app that only listens hears from the start
		}
	}
}

static void link_down(pkt_bt_t *b)
{
	if (b->connected) {
		b->connected = false;
		sess_end(b);
	}
	b->npeers = 0;
	b->via = PKT_BT_VIA_NONE;
	b->send_wait = false;
	b->again_due = false;
	b->again_len = 0;
	b->payload = 0;
}

// A peer is its address: the line's up to the kind (",SPP"), at most PKT_BT_ADDR - 1 characters
static size_t addr_len(const char *a)
{
	size_t k = strcspn(a, ",");
	return k < PKT_BT_ADDR - 1u ? k : PKT_BT_ADDR - 1u;
}

static int peer_find(const pkt_bt_t *b, const char *a)
{
	size_t k = addr_len(a);
	for (uint8_t i = 0; i < b->npeers; i++) {
		if (strlen(b->peers[i]) == k && strncmp(b->peers[i], a, k) == 0) {
			return i;
		}
	}
	return -1;
}

// "+CONN:" and an address, then the kind (",SPP" classic, ",HOSTDEVICE" a BLE central): one more peer (the same again:
// still one); replies go to the last one's transport until a peer writes
static void conn(pkt_bt_t *b, const char *a)
{
	const char *kind = strchr(a, ',');
	bool spp = kind != NULL && strcmp(kind, ",SPP") == 0;
	if (peer_find(b, a) < 0 && b->npeers < PKT_BT_PEERS) {
		size_t k = addr_len(a);
		memcpy(b->peers[b->npeers], a, k);
		b->peers[b->npeers][k] = '\0';
		b->npeers++;
	}
	link_up(b);
	b->guess = spp ? PKT_BT_VIA_SPP : PKT_BT_VIA_BLE;
}

// "+DISC:" and an address: that peer gone, the link with the last. An address never connected is the one peer's when
// there is one (the module may name it otherwise going than coming)
static void disc(pkt_bt_t *b, const char *a)
{
	int i = peer_find(b, a);
	if (i < 0 && b->npeers <= 1u) {
		link_down(b);
		return;
	}
	if (i >= 0) {
		b->npeers--;
		memmove(b->peers[i], b->peers[i + 1], (size_t)(b->npeers - (uint8_t)i) * PKT_BT_ADDR);
		if (b->npeers == 0) {
			link_down(b);
		}
	}
}

// "+DATA:00,<len>" (BLE) or "+ADATA:00,<len>" (SPP): the channel and length; the payload follows
static void tunnel(pkt_bt_t *b, const char *s, uint8_t via)
{
	const char *c = strchr(s, ',');
	int32_t len = c != NULL ? number(c + 1) : -1;
	if (len <= 0 || len > (int32_t)PKT_BT_PAYLOAD_MAX) {
		b->junk++;
		return;
	}
	if (via == PKT_BT_VIA_BLE && c - s == 2) {
		b->chan[0] = s[0];
		b->chan[1] = s[1];
	}
	if (via == PKT_BT_VIA_SPP) {
		b->spp_in++;
	}
	link_up(b);	// a write is a link, whatever the connection lines said
	b->via = via;
	b->payload_via = via;
	b->payload_start = true;
	b->payload = (uint16_t)len;
}

static void log_line(pkt_bt_t *b, const char *s)
{
	char *l = b->log[b->log_at];
	size_t k = strlen(s);
	k = k < PKT_BT_LOG_LEN - 1u ? k : PKT_BT_LOG_LEN - 1u;
	memcpy(l, s, k);
	l[k] = '\0';
	b->log_at = (uint8_t)((b->log_at + 1u) % PKT_BT_LOG);
}

static void line(pkt_bt_t *b, const char *s)
{
	b->lines++;
	b->present = true;
	log_line(b, s);
	if (strcmp(s, "OK") == 0) {
		b->send_wait = false;
	} else if (starts(s, "ERR") || starts(s, "+ERR")) {
		if (b->send_wait) {
			const char *c = strchr(s, ':');
			bool absent = c != NULL && number(c + 1) == 1;	// ERR:1: nothing connected on that transport
			b->send_wait = false;
			b->refused++;
			if (absent && b->via == PKT_BT_VIA_NONE) {
				b->guess = b->guess == PKT_BT_VIA_BLE ? PKT_BT_VIA_SPP : PKT_BT_VIA_BLE;
			}
			// Else (ERR:4 seen over SPP: not ready): the same bytes again shortly, a few times
			if (!absent && b->again_len != 0 && b->tries < PKT_BT_TRIES) {
				b->again_due = true;
			} else {
				b->again_len = 0;
			}
		}
	} else if (strcmp(s, "+READY") == 0) {
		b->readies++;
		link_down(b);
	} else if (named(s, "+VER")) {
		size_t k = strlen(s + 5);
		k = k < PKT_BT_VER_MAX - 1u ? k : PKT_BT_VER_MAX - 1u;
		memcpy(b->ver, s + 5, k);
		b->ver[k] = '\0';
		if (!b->scanned) {
			b->scanned = true;
			send(b, "AT+SCAN=1\r\n", 11);	// classic (SPP) takes connections only after a scan
		}
	} else if (named(s, "+CONN")) {
		conn(b, s + 6);
	} else if (named(s, "+DISC")) {
		disc(b, s + 6);
	} else if (starts(s, "+DATA:")) {
		tunnel(b, s + 6, PKT_BT_VIA_BLE);
	} else if (starts(s, "+ADATA:")) {
		tunnel(b, s + 7, PKT_BT_VIA_SPP);
	}
}

// A payload's bytes: the session's (the setting Terminal: the first byte decides it)
// The typed bytes gathered, to the terminal: a write whole (the terminal tells a phone's lines from a terminal's keys by
// them), in parts only past PKT_BT_TYPED
static void typed_flush(pkt_bt_t *b, uint32_t now_ms)
{
	if (b->typed_n == 0) {
		return;
	}
	pkt_bt_term_in(b->typed, b->typed_n, now_ms);
	b->typed_n = 0;
	if (pkt_bt_term_kiss()) {
		b->sess = PKT_BT_SESS_NONE;	// the terminal closed itself: no end call
		kiss_on(b, true);
	}
}

// k of a payload's bytes; last: its end
static void payload(pkt_bt_t *b, const uint8_t *p, size_t k, bool last, uint32_t now_ms)
{
	bool start = b->payload_start;
	b->payload_start = false;
	if (!b->connected || k == 0) {
		return;
	}
	if (b->sess == PKT_BT_SESS_NONE) {
		if (p[0] == FEND) {
			kiss_on(b, false);
		} else {
			term_on(b);
		}
	} else if (b->sess == PKT_BT_SESS_KISS && b->from_term && start && p[0] == 0x03u) {
		sess_end(b);		// Ctrl-C: back to the terminal (it opens at the prompt)
		term_on(b);
	}
	if (b->sess == PKT_BT_SESS_KISS) {
		b->frames_in += (uint32_t)pkt_bt_kiss_in(p, k, now_ms);
		return;
	}
	while (k > 0) {
		size_t m = PKT_BT_TYPED - b->typed_n;
		m = m < k ? m : k;
		memcpy(b->typed + b->typed_n, p, m);
		b->typed_n = (uint16_t)(b->typed_n + m);
		p += m;
		k -= m;
		if (b->typed_n == PKT_BT_TYPED) {
			typed_flush(b, now_ms);
		}
	}
	if (last) {
		typed_flush(b, now_ms);
	}
}

void pkt_bt_bytes(pkt_bt_t *b, const uint8_t *buf, size_t n, uint32_t now_ms)
{
	size_t i = 0;
	while (i < n) {
		if (b->payload != 0) {
			size_t k = n - i < b->payload ? n - i : b->payload;
			payload(b, buf + i, k, k == b->payload, now_ms);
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

// One send: the header for the transport, then the bytes; the next waits for the OK
static void send_payload(pkt_bt_t *b, const uint8_t *p, size_t k, uint32_t now_ms)
{
	uint8_t via = b->via != PKT_BT_VIA_NONE ? b->via : b->guess;
	char h[24];
	size_t m = 0;
	const char *cmd = via == PKT_BT_VIA_SPP ? "AT+ADATA=01," : "AT+DATA=";
	while (*cmd != '\0') {
		h[m++] = *cmd++;
	}
	if (via != PKT_BT_VIA_SPP) {
		h[m++] = b->chan[0];
		h[m++] = b->chan[1];
		h[m++] = ',';
	}
	h[m++] = (char)('0' + k / 100u);
	h[m++] = (char)('0' + k / 10u % 10u);
	h[m++] = (char)('0' + k % 10u);
	h[m++] = '\r';
	h[m++] = '\n';
	send(b, h, m);
	b->io->write(p, k);
	b->bytes_out += (uint32_t)k;
	b->send_wait = true;
	b->send_ms = now_ms;
	if (p != again) {
		memcpy(again, p, k);	// k <= PKT_BT_PAYLOAD_MAX < WIRE_MAX
		b->again_len = (uint16_t)k;
		b->tries = 0;
	}
}

// A refused send's bytes once more, PKT_BT_RETRY_MS after it went; false: none due
static bool send_again(pkt_bt_t *b, uint32_t now_ms)
{
	if (!b->again_due) {
		return false;
	}
	if (now_ms - b->send_ms < PKT_BT_RETRY_MS) {
		return true;		// due, not yet: nothing else goes first
	}
	b->again_due = false;
	b->tries++;
	b->retries++;
	send_payload(b, again, b->again_len, now_ms);
	return true;
}

// One frame from the TNC to the peer: KISS encoded, in one send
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
	send_payload(b, w, k, now_ms);
	b->frames_out++;
}

// The terminal's text waiting, up to a send's worth; false: none
static bool text_out(pkt_bt_t *b, uint32_t now_ms)
{
	uint8_t t[PKT_BT_TEXT_MAX];
	size_t n = pkt_bt_term_take(t, sizeof(t));
	if (n == 0) {
		return false;
	}
	send_payload(b, t, n, now_ms);
	b->text_out += (uint32_t)n;
	return true;
}

void pkt_bt_init(pkt_bt_t *b, const pkt_bt_io_t *io)
{
	memset(b, 0, sizeof(*b));
	b->io = io;
	b->chan[0] = '0';
	b->chan[1] = '0';
	b->state = PKT_BT_OFF;
	b->guess = PKT_BT_VIA_BLE;
}

static void go(pkt_bt_t *b, pkt_bt_state_t st, uint32_t now_ms)
{
	b->state = (uint8_t)st;
	b->t = now_ms;
	b->probes = 0;
}

// The setting moved between KISS and Terminal with a peer connected: its session ends; KISS starts again at once,
// Terminal at the peer's next byte
static void want_moved(pkt_bt_t *b)
{
	if (!b->connected) {
		return;
	}
	if (b->want == PKT_BT_WANT_KISS && b->sess != PKT_BT_SESS_KISS) {
		sess_end(b);
		kiss_on(b, false);
	} else if (b->want == PKT_BT_WANT_TERM && b->sess == PKT_BT_SESS_KISS && !b->from_term) {
		sess_end(b);
	}
}

bool pkt_bt_tunnel_start(pkt_bt_t *b, uint32_t now_ms)
{
	if (b->io == NULL || b->io->baud == NULL || !b->started || b->state == PKT_BT_OFF) {
		return false;
	}
	link_down(b);
	b->tunnel = true;
	b->tun_op = 0;
	b->tun_ms = now_ms;
	return true;
}

static void tunnel_end(pkt_bt_t *b, uint32_t now_ms)
{
	b->tunnel = false;
	b->io->baud(PKT_BT_BAUD);
	b->present = false;
	b->scanned = false;
	b->n = 0;
	b->payload = 0;
	b->ver[0] = '\0';
	go(b, PKT_BT_PROBE, now_ms);
}

void pkt_bt_tunnel_in(pkt_bt_t *b, const uint8_t *buf, size_t n, uint32_t now_ms)
{
	size_t from = 0;		// plain bytes from here to i are the module's

	b->tun_ms = now_ms;
	for (size_t i = 0; i < n && b->tunnel; i++) {
		uint8_t c = buf[i];
		if (b->tun_op == 0) {
			if (c == PKT_BT_TUN_ESC) {
				if (i > from) {
					b->io->write(buf + from, i - from);
				}
				b->tun_op = PKT_BT_TUN_ESC;
			}
			continue;
		}
		if (b->tun_op == PKT_BT_TUN_ESC) {
			b->tun_op = 0;
			b->tun_n = 0;
			b->tun_arg = 0;
			if (c == PKT_BT_TUN_ESC) {
				b->io->write(&c, 1);
			} else if (c == 'B' || c == 'P') {
				b->tun_op = c;
			} else if (c == 'Q') {
				tunnel_end(b, now_ms);
			}
		} else {
			b->tun_arg |= (uint32_t)c << (8u * b->tun_n++);
			if (b->tun_op == 'P') {
				b->io->supply(c != 0);
				b->tun_op = 0;
			} else if (b->tun_n == 4u) {
				if (b->tun_arg >= 9600u && b->tun_arg <= 460800u) {
					b->io->baud(b->tun_arg);
				}
				b->tun_op = 0;
			}
		}
		from = i + 1u;
	}
	if (b->tunnel && b->tun_op == 0 && n > from) {
		b->io->write(buf + from, n - from);
	}
}

size_t pkt_bt_tunnel_out(pkt_bt_t *b, uint8_t *buf, size_t max, uint32_t now_ms)
{
	if (!b->tunnel) {
		return 0;
	}
	if (now_ms - b->tun_ms >= PKT_BT_TUN_IDLE_MS) {
		tunnel_end(b, now_ms);
		return 0;
	}
	return b->io->read(buf, max);
}

void pkt_bt_poll(pkt_bt_t *b, uint8_t want, uint32_t now_ms)
{
	uint8_t buf[64];
	size_t n;

	if (b->io == NULL || b->tunnel) {
		return;
	}
	if (want == PKT_BT_WANT_OFF) {
		if (b->state != PKT_BT_OFF) {
			link_down(b);
			b->io->supply(false);
			go(b, PKT_BT_OFF, now_ms);
		}
		b->want = want;
		return;
	}
	if (want != b->want) {
		b->want = want;
		want_moved(b);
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
		b->scanned = false;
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
			if (send_again(b, now_ms)) {
				break;
			}
			if (b->sess == PKT_BT_SESS_TERM) {
				if (!text_out(b, now_ms)) {
					break;
				}
				continue;
			}
			if (b->sess != PKT_BT_SESS_KISS) {
				break;		// the peer's first byte still to say what it is
			}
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
