// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS over Bluetooth (CONFIG_PKT_BT): the radio's Bluetooth module carries the KISS TNC to a phone or a computer, as
// KISS over TCP does on the USB network (core/net/kiss_tcp.c). The module is the DM-36's (Baofeng's ET25, "+VER:
// ET25_BFDZ"; its AT lines on a UART at 115200 8N1, its supply on a pin); the board gives the UART and the supply
// (pkt_bt_io_t), this file the module's lines, the link and the frames. Portable: no RTOS, no registers; the host tests
// run it.
//
// The module's side (measured on a DM-36, 2026-12-18; docs/BLUETOOTH.md):
//   supply on            "+READY" after about 0.3 s
//   AT+VER?              "+VER:ET25_BFDZ" (any line at all is the module)
//   a central connects   "+CONN:<address>"; it goes: "+DISC:<address>" (or "+CONN:" with the all-zero address)
//   the central writes   "+DATA:00,<len>" CR LF, then the len bytes as they came (binary: KISS needs no escaping
//                        here). Over BLE it writes the serial service FFE1's characteristic FFE3
//   we send              "AT+DATA=00,<len>" CR LF and the len bytes (len 1-999 in decimal), answered "OK"; the
//                        central gets them as notifications on FFE2. "+ERR:n" for a command the module refuses
// Lines start with '+', 'O' (OK) or 'E' and end with LF (a CR before it is dropped); anything else between them is
// skipped.
//
// What we do with it: while a central is connected, it is a KISS host. Its bytes go to the KISS decoder the serial port
// and KISS over TCP share (aprs_host_kiss_bytes, APRS_KISS_BT), and what the TNC has for the host goes to it instead of
// the serial port, a KISS frame per send, the next after the module's OK (or a time-out). A connected central makes KISS
// live (aprs_kiss_bt): a phone's APRS or packet app needs nothing set on the radio first. Settings > Connections >
// Bluetooth off (settings bt_off) switches the module's supply off.
#ifndef PKT_BT_H
#define PKT_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The board's module: its UART (read never waits; write may sleep the calling task while the FIFO is full) and supply.
// start: the UART set up and its receive interrupt on, before the first supply on
typedef struct {
	void (*start)(void);
	void (*supply)(bool on);
	size_t (*read)(uint8_t *buf, size_t max);
	size_t (*write)(const uint8_t *buf, size_t len);
} pkt_bt_io_t;

#define PKT_BT_LINE_KEEP	48u	// the bytes of a line kept: every field read sits in them
#define PKT_BT_LINE_MAX		300u	// a longer line is junk (lost sync): dropped
#define PKT_BT_PAYLOAD_MAX	999u	// the tunnel's length has 1-3 digits
#define PKT_BT_BOOT_MS		1500u	// supply on to a module that answers (+READY ends the wait early)
#define PKT_BT_PROBE_MS		300u
#define PKT_BT_PROBES		5u
#define PKT_BT_SEND_MS		1000u	// a send's OK, else the next goes anyway
#define PKT_BT_VER_MAX		24u

typedef enum { PKT_BT_OFF, PKT_BT_BOOT, PKT_BT_PROBE, PKT_BT_ON, PKT_BT_ABSENT } pkt_bt_state_t;

typedef struct {
	const pkt_bt_io_t *io;
	uint8_t state;			// pkt_bt_state_t
	uint8_t probes;
	uint32_t t;			// when the state (or the last probe) began
	char line[PKT_BT_LINE_KEEP];
	uint16_t n;			// the line's bytes so far (counts past PKT_BT_LINE_KEEP)
	uint16_t payload;		// tunnel bytes still to come (0: lines)
	char chan[3];			// the tunnel's channel, as the last +DATA had it ("00")
	bool started;			// io->start done (once)
	bool present;			// a line came since the supply went on
	bool connected;
	bool send_wait;			// a send waits for its OK
	uint32_t send_ms;
	char ver[PKT_BT_VER_MAX];	// the module's version, "" before +VER
	uint32_t lines, junk, readies, conns, bytes_in, bytes_out, frames_in, frames_out, refused, timeouts, dropped;
} pkt_bt_t;

// The radio's (the glue's) calls; the host tests give their own
void pkt_bt_init(pkt_bt_t *b, const pkt_bt_io_t *io);
// From the host link task's loop: the setting (want: the module on), the module's bytes, the link, the frames out
void pkt_bt_poll(pkt_bt_t *b, bool want, uint32_t now_ms);
// A central is connected and takes what the TNC has for the host (the serial port leaves it alone meanwhile)
static inline bool pkt_bt_taken(const pkt_bt_t *b)
{
	return b->state == PKT_BT_ON && b->connected;
}

// The parts, for the host tests
void pkt_bt_bytes(pkt_bt_t *b, const uint8_t *buf, size_t n, uint32_t now_ms);

// What the glue gives pkt_bt.c (aprs_host.c's shared KISS decoder and output, aprs_ax25.c's KISS state)
size_t pkt_bt_kiss_in(const uint8_t *buf, size_t n, uint32_t now_ms);	// frames passed on
void pkt_bt_kiss_end(void);						// a half frame of ours is dropped
size_t pkt_bt_frame_take(uint8_t *out, size_t max);			// the next frame for the host, type first
void pkt_bt_live(bool on);						// a central is the KISS host

#endif
