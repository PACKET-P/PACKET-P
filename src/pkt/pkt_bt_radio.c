// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS and the terminal over Bluetooth on the radio (pkt_bt_radio.h): pkt_bt.c's module, link and frames wired to the
// APRS host side (the KISS decoder the serial port and KISS over TCP share, the TNC's output, the Bluetooth terminal)
// and to the Bluetooth setting
#include "config.h"
#if CONFIG_PKT_BT	// the whole file
#include "pkt/pkt_bt_radio.h"
#include "aprs/aprs.h"
#include "aprs/aprs_host.h"
#include "settings/settings.h"
#if CONFIG_NET_TCP
#include "net/net.h"
#endif

static pkt_bt_t bt;
static bool inited;

size_t pkt_bt_kiss_in(const uint8_t *buf, size_t n, uint32_t now_ms)
{
	return aprs_host_kiss_bytes(APRS_KISS_BT, buf, n, now_ms);
}

void pkt_bt_kiss_end(void)
{
	aprs_host_kiss_end(APRS_KISS_BT);
}

size_t pkt_bt_frame_take(uint8_t *out, size_t max)
{
#if CONFIG_NET_TCP
	if (net_tnc_taken()) {
		return 0;	// KISS over TCP or APRS-IS has the output (core/net); the central waits
	}
#endif
	return aprs_host_frame_take(out, max);
}

void pkt_bt_live(bool on)
{
	aprs_kiss_bt(on);
}

void pkt_bt_term_in(const uint8_t *buf, size_t n, uint32_t now_ms)
{
	aprs_host_bt_input(buf, n, now_ms);
}

size_t pkt_bt_term_take(uint8_t *out, size_t max)
{
	return aprs_host_bt_output(out, max);
}

void pkt_bt_term_end(void)
{
	aprs_host_bt_close();
}

bool pkt_bt_term_kiss(void)
{
	return aprs_host_bt_kiss_on();
}

// Settings > Connections > Bluetooth: Off (bt_off), else KISS or Terminal (bt_term)
static uint8_t want(void)
{
	if (SETTINGS_FIELD(bt_off) != 0) {
		return PKT_BT_WANT_OFF;
	}
	return SETTINGS_FIELD(bt_term) != 0 ? PKT_BT_WANT_TERM : PKT_BT_WANT_KISS;
}

void pkt_bt_service(uint32_t now_ms)
{
	if (!inited) {
		pkt_bt_init(&bt, &pkt_bt_board_io);
		inited = true;
	}
	pkt_bt_poll(&bt, want(), now_ms);
	aprs_host_bt_service();
}

bool pkt_bt_service_tunnel_start(uint32_t now_ms)
{
	return inited && pkt_bt_tunnel_start(&bt, now_ms);
}

bool pkt_bt_service_tunnel(void)
{
	return bt.tunnel;
}

void pkt_bt_service_tunnel_in(const uint8_t *buf, size_t n, uint32_t now_ms)
{
	pkt_bt_tunnel_in(&bt, buf, n, now_ms);
}

size_t pkt_bt_service_tunnel_out(uint8_t *buf, size_t max, uint32_t now_ms)
{
	return pkt_bt_tunnel_out(&bt, buf, max, now_ms);
}

bool pkt_bt_service_taken(void)
{
	return pkt_bt_taken(&bt);
}

bool pkt_bt_service_present(void)
{
	return bt.state != PKT_BT_ABSENT;
}

void pkt_bt_view(dl_text_t *t)
{
	static const char *const states[] = { "off", "boot", "probe", "on", "absent" };
	static const char *const sess[] = { "none", "kiss", "term" };
	static const char *const via[] = { "none", "ble", "spp" };
	dl_text(t, "bt.state=%s\nbt.ver=%s\nbt.connected=%u\nbt.peers=%u\nbt.sess=%s\nbt.via=%s\nbt.conns=%u\n"
		"bt.lines=%u\nbt.junk=%u\nbt.readies=%u\nbt.bytes_in=%u\nbt.bytes_out=%u\nbt.frames_in=%u\n"
		"bt.frames_out=%u\nbt.refused=%u\nbt.timeouts=%u\nbt.dropped=%u\nbt.spp_in=%u\nbt.terms=%u\n"
		"bt.text_out=%u\n",
		bt.state < sizeof(states) / sizeof(states[0]) ? states[bt.state] : "?", bt.ver, bt.connected,
		(unsigned)bt.npeers, bt.sess < 3u ? sess[bt.sess] : "?", bt.via < 3u ? via[bt.via] : "?",
		(unsigned)bt.conns, (unsigned)bt.lines, (unsigned)bt.junk, (unsigned)bt.readies, (unsigned)bt.bytes_in,
		(unsigned)bt.bytes_out, (unsigned)bt.frames_in, (unsigned)bt.frames_out, (unsigned)bt.refused,
		(unsigned)bt.timeouts, (unsigned)bt.dropped, (unsigned)bt.spp_in, (unsigned)bt.terms,
		(unsigned)bt.text_out);
	for (unsigned i = 0; i < PKT_BT_LOG; i++) {	// the module's last lines, oldest first
		dl_text(t, "bt.log%u=%s\n", i, bt.log[(bt.log_at + i) % PKT_BT_LOG]);
	}
}

#endif	// CONFIG_PKT_BT
