// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS over Bluetooth (CONFIG_PKT_BT): the radio's Bluetooth module carries the KISS TNC to a phone or a computer, as
// KISS over TCP does on the USB network (core/net/kiss_tcp.c). The module is the DM-36's (Baofeng's ET25, "+VER:
// ET25_BFDZ"; its AT lines on a UART at 115200 8N1, its supply on a pin); the board gives the UART and the supply
// (pkt_bt_io_t), this file the module's lines, the link and the frames. Portable: no RTOS, no registers; the host tests
// run it.
//
// The module's side (measured on a DM-36, 2026-12-18; docs/BLUETOOTH.md). Two transports, the same lines:
//   supply on            "+READY" after about 0.3 s
//   AT+VER?              "+VER:ET25_BFDZ" (any line at all is the module)
//   AT+SCAN=1            a classic inquiry ("+SCAN:<address>,<class>,<rssi>,<name>" each, "+SCAN:000000000000" at
//                        the end); before one the module takes no classic connections, after it SPP pairs
//   a peer connects      "+CONN:<address>,<kind>"; it goes: "+DISC:<address>,<kind>". A BLE central: its address,
//                        HOSTDEVICE; SPP: zeros, SPP. A set of them, the link down when the last goes
//   BLE: the central     "+DATA:00,<len>" CR LF, then the len bytes as they came (binary). It writes the serial
//        writes          service FFE1's characteristic FFE3
//   BLE: we send         "AT+DATA=00,<len>" CR LF and the len bytes (len 1-999 in decimal), answered "OK"; the
//                        central gets them as notifications on FFE2
//   SPP: the peer writes "+ADATA:00,<len>" CR LF and the bytes (Serial Port Profile, UUID 0x1101, after pairing)
//   SPP: we send         "AT+ADATA=01,<len>" CR LF and the bytes, answered "OK"
//   either, refused      "ERR:1" (also "+ERR:n"): nothing connected on that transport; "+ERR:4" over SPP: not
//                        ready (at a connection's start; and for good some 15 s into one from Windows: SPP from
//                        Windows isn't dependable, docs/BLUETOOTH.md). A refusal but ERR:1 is sent again
// Lines start with '+', 'O' (OK) or 'E' and end with LF (a CR before it is dropped); anything else between them is
// skipped.
//
// What we do with it: a connected peer is a KISS host or a terminal user, by the setting (want). KISS: its bytes go to
// the KISS decoder the serial port and KISS over TCP share (aprs_host_kiss_bytes, APRS_KISS_BT), and what the TNC has
// for the host goes to it instead of the serial port, a KISS frame per send, the next after the module's OK (or a
// time-out); a connected peer makes KISS live (aprs_kiss_bt) from the start, so an app that only listens hears. Terminal:
// the first byte the peer sends decides: a FEND is a KISS app (the session as above), anything else the TNC2-like
// terminal (pkt_term.c), its text out in sends of up to PKT_BT_TEXT_MAX; its KISS ON makes the session KISS, a Ctrl-C at
// a write's start back. Replies go on the transport the peer last wrote on (before any write: BLE, then SPP after a
// refusal). Settings > Connections > Bluetooth Off (settings bt_off) switches the module's supply off.
#ifndef PKT_BT_H
#define PKT_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The tunnel (pkt_bt_tunnel_*; the debug link's BT command starts it, as RadioFoundry's; the tools are in dm36-jieli-bt-tools): a computer on the
// radio's serial port talks to the module itself, for its firmware's own tools. The computer's bytes go to the module,
// the module's come back as they are; what the computer sends the radio is behind PKT_BT_TUN_ESC:
//   ESC ESC         one ESC byte for the module
//   ESC 'B' u32     the module UART's baud rate (little endian; 9600 to 460800), once what was sent before has left
//   ESC 'P' u8      the module's supply off (0) or on (1)
//   ESC 'Q'         the end, as PKT_BT_TUN_IDLE_MS without a byte from the computer
// The end never touches the supply (the module may be writing its flash): the rate goes back to 115200 and the module is
// asked for its version again.

// The board's module: its UART (read never waits; write may sleep the calling task while the FIFO is full) and supply.
// start: the UART set up and its receive interrupt on, before the first supply on
typedef struct {
	void (*start)(void);
	void (*supply)(bool on);
	size_t (*read)(uint8_t *buf, size_t max);
	size_t (*write)(const uint8_t *buf, size_t len);
	void (*baud)(uint32_t baud);	// once what was written has left; the start's rate is 115200 (NULL: no tunnel)
} pkt_bt_io_t;

#define PKT_BT_LINE_KEEP	48u	// the bytes of a line kept: every field read sits in them
#define PKT_BT_LINE_MAX		300u	// a longer line is junk (lost sync): dropped
#define PKT_BT_PAYLOAD_MAX	999u	// the tunnel's length has 1-3 digits
#define PKT_BT_BOOT_MS		1500u	// supply on to a module that answers (+READY ends the wait early)
#define PKT_BT_PROBE_MS		300u
#define PKT_BT_PROBES		5u
#define PKT_BT_SEND_MS		1000u	// a send's OK, else the next goes anyway
#define PKT_BT_TRIES		3u	// a send refused (not ERR:1) goes again this many times
#define PKT_BT_RETRY_MS		300u
#define PKT_BT_VER_MAX		24u
#define PKT_BT_TEXT_MAX		240u	// terminal text per send
#define PKT_BT_TYPED		256u	// a write to the terminal gathered whole up to this
#define PKT_BT_PEERS		3u	// connected addresses tracked (a BLE central, an SPP peer, a pairing)
#define PKT_BT_ADDR		13u	// 12 hex digits
#define PKT_BT_TUN_ESC		0x10u
#define PKT_BT_TUN_IDLE_MS	30000u
#define PKT_BT_BAUD		115200u
#define PKT_BT_LOG		4u	// the module's last lines kept for the debug view
#define PKT_BT_LOG_LEN		40u

typedef enum { PKT_BT_WANT_OFF, PKT_BT_WANT_KISS, PKT_BT_WANT_TERM } pkt_bt_want_t;	// the setting
typedef enum { PKT_BT_SESS_NONE, PKT_BT_SESS_KISS, PKT_BT_SESS_TERM } pkt_bt_sess_t;	// what the peer is
typedef enum { PKT_BT_VIA_NONE, PKT_BT_VIA_BLE, PKT_BT_VIA_SPP } pkt_bt_via_t;		// the transport

typedef enum { PKT_BT_OFF, PKT_BT_BOOT, PKT_BT_PROBE, PKT_BT_ON, PKT_BT_ABSENT } pkt_bt_state_t;

typedef struct {
	const pkt_bt_io_t *io;
	uint8_t state;			// pkt_bt_state_t
	uint8_t probes;
	uint32_t t;			// when the state (or the last probe) began
	char line[PKT_BT_LINE_KEEP];
	uint16_t n;			// the line's bytes so far (counts past PKT_BT_LINE_KEEP)
	uint16_t payload;		// tunnel bytes still to come (0: lines)
	char chan[3];			// the BLE tunnel's channel, as the last +DATA had it ("00")
	uint8_t want;			// pkt_bt_want_t, the last poll's
	uint8_t sess;			// pkt_bt_sess_t
	uint8_t via;			// pkt_bt_via_t: the transport the peer last wrote on
	uint8_t guess;			// pkt_bt_via_t to send on before any write (BLE, SPP after a refusal)
	uint8_t payload_via;		// the transport of the payload under way
	bool payload_start;		// its first byte still to come
	bool from_term;			// a KISS session the terminal's KISS ON began (a Ctrl-C leads back)
	uint8_t typed[PKT_BT_TYPED];	// a terminal write so far
	uint16_t typed_n;
	uint8_t npeers;
	char peers[PKT_BT_PEERS][PKT_BT_ADDR];
	char log[PKT_BT_LOG][PKT_BT_LOG_LEN];	// the last lines, oldest at log_at
	uint8_t log_at;
	bool started;			// io->start done (once)
	bool tunnel;			// a computer has the module
	uint8_t tun_op, tun_n;		// the escape under way (PKT_BT_TUN_ESC: its letter next) and its argument's bytes
	uint32_t tun_arg, tun_ms;	// the argument; when the computer last sent
	bool present;			// a line came since the supply went on
	bool scanned;			// AT+SCAN=1 sent since (after +VER)
	bool connected;
	bool send_wait;			// a send waits for its OK
	uint32_t send_ms;		// when the last send went
	bool again_due;			// the last send was refused: it goes again
	uint8_t tries;
	uint16_t again_len;		// its length (0: nothing to send again)
	char ver[PKT_BT_VER_MAX];	// the module's version, "" before +VER
	uint32_t lines, junk, readies, conns, bytes_in, bytes_out, frames_in, frames_out, refused, timeouts, dropped;
	uint32_t spp_in, terms, text_out, retries;	// SPP payloads, terminal sessions, text bytes sent, sends again
} pkt_bt_t;

// The radio's (the glue's) calls; the host tests give their own
void pkt_bt_init(pkt_bt_t *b, const pkt_bt_io_t *io);
// From the host link task's loop: the setting (pkt_bt_want_t), the module's bytes, the link, the frames and text out
void pkt_bt_poll(pkt_bt_t *b, uint8_t want, uint32_t now_ms);
// A KISS peer is connected and takes what the TNC has for the host (the serial port leaves it alone meanwhile)
static inline bool pkt_bt_taken(const pkt_bt_t *b)
{
	return b->state == PKT_BT_ON && b->connected && b->sess == PKT_BT_SESS_KISS;
}

// The tunnel, on the host link task. start: false with Bluetooth off; a module that
// doesn't answer (PKT_BT_ABSENT, its supply off) may be one whose update was cut short. in: the computer's bytes.
// out: the module's bytes for the computer (0: none), and the time-out. pkt_bt_poll does nothing meanwhile
bool pkt_bt_tunnel_start(pkt_bt_t *b, uint32_t now_ms);
void pkt_bt_tunnel_in(pkt_bt_t *b, const uint8_t *buf, size_t n, uint32_t now_ms);
size_t pkt_bt_tunnel_out(pkt_bt_t *b, uint8_t *buf, size_t max, uint32_t now_ms);

// The parts, for the host tests
void pkt_bt_bytes(pkt_bt_t *b, const uint8_t *buf, size_t n, uint32_t now_ms);

// What the glue gives pkt_bt.c (aprs_host.c's shared KISS decoder and output, aprs_ax25.c's KISS state)
size_t pkt_bt_kiss_in(const uint8_t *buf, size_t n, uint32_t now_ms);	// frames passed on
void pkt_bt_kiss_end(void);						// a half frame of ours is dropped
size_t pkt_bt_frame_take(uint8_t *out, size_t max);			// the next frame for the host, type first
void pkt_bt_live(bool on);						// a peer is the KISS host
// The terminal (aprs_host.c's Bluetooth terminal)
void pkt_bt_term_in(const uint8_t *buf, size_t n, uint32_t now_ms);	// typed (opens it if closed)
size_t pkt_bt_term_take(uint8_t *out, size_t max);			// its text out
void pkt_bt_term_end(void);						// the peer went
bool pkt_bt_term_kiss(void);						// KISS ON typed (once)

#endif
