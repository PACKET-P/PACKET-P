// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS over Bluetooth on the radio (pkt_bt_radio.h): pkt_bt.c's module, link and frames wired to the APRS host side
// (the KISS decoder the serial port and KISS over TCP share, the TNC's output) and to the Bluetooth setting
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

void pkt_bt_service(uint32_t now_ms)
{
	if (!inited) {
		pkt_bt_init(&bt, &pkt_bt_board_io);
		inited = true;
	}
	pkt_bt_poll(&bt, SETTINGS_FIELD(bt_off) == 0, now_ms);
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
	dl_text(t, "bt.state=%s\nbt.ver=%s\nbt.connected=%u\nbt.conns=%u\nbt.lines=%u\nbt.junk=%u\nbt.readies=%u\n"
		"bt.bytes_in=%u\nbt.bytes_out=%u\nbt.frames_in=%u\nbt.frames_out=%u\nbt.refused=%u\nbt.timeouts=%u\n"
		"bt.dropped=%u\n",
		bt.state < sizeof(states) / sizeof(states[0]) ? states[bt.state] : "?", bt.ver, bt.connected,
		(unsigned)bt.conns, (unsigned)bt.lines, (unsigned)bt.junk, (unsigned)bt.readies, (unsigned)bt.bytes_in,
		(unsigned)bt.bytes_out, (unsigned)bt.frames_in, (unsigned)bt.frames_out, (unsigned)bt.refused,
		(unsigned)bt.timeouts, (unsigned)bt.dropped);
}

#endif	// CONFIG_PKT_BT
