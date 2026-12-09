// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// The NinoTNC baseband packet modes as air interface modes (pkt_air.h)
#include "pkt_air.h"
#ifdef PKT_AIR_DEBUG
#include <stdio.h>
#include "../air/air_syms.h"
#endif

// pkt_cap.c where it is built (a radio's bench build); weak: the host tests run without it
void pkt_cap_trigger(void) __attribute__((weak));

#include <string.h>

#include "../../hal/hal_radio.h"

#define SYNC_NORMAL	0
#define SYNC_INVERTED	1
#define PREAMBLE	0x77u	// as dibits 01 11 01 11: +3 -3 +3 -3, the alternating preamble (the provider's idle byte)
#define PREAMBLE_2L	0x55u	// the same alternation as 2-level data bits (1 = +3): 0x77 there is - + + + - + + +
#define SPACER_BYTES	10u	// preamble bytes after each frame: the next sync's run-in and the filter's tail

static inline bool four(const air_mode_t *m)
{
	return m->profile.levels == 4;
}

static inline uint8_t sym_at(const uint8_t *p, size_t i)
{
	return (uint8_t)((p[i >> 2] >> (6u - 2u * (i & 3u))) & 3u);
}

static inline void sym_put(uint8_t *p, size_t i, uint8_t d)
{
	unsigned sh = 6u - 2u * (i & 3u);
	p[i >> 2] = (uint8_t)((p[i >> 2] & ~(3u << sh)) | ((d & 3u) << sh));
}

// Bytes back out of channel symbols from symbol `at`: four a byte (the dibit is the bit pair), or eight (+ is a 1).
// inverted: the received sense is upside down
static void syms_to_bytes(const air_mode_t *m, const uint8_t *hard, size_t at, bool inverted, uint8_t *out, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		uint8_t b = 0;
		if (four(m)) {
			for (unsigned k = 0; k < 4u; k++) {
				uint8_t d = sym_at(hard, at++);
				b = (uint8_t)((b << 2) | (inverted ? d ^ 2u : d));
			}
		} else {
			for (unsigned k = 0; k < 8u; k++) {
				bool pos = (sym_at(hard, at++) & 2u) == 0;	// 01 or 00: above centre
				b = (uint8_t)((b << 1) | (pos != inverted ? 1u : 0u));
			}
		}
		out[i] = b;
	}
}

static inline unsigned sync_syms(const air_mode_t *m)
{
	return four(m) ? PKT_C4FSK_SYNC_SYMS : PKT_GFSK_SYNC_SYMS;
}

static inline unsigned syms_per_byte(const air_mode_t *m)
{
	return four(m) ? 4u : 8u;
}

static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	pkt_air_rx_t *rx = ctx;
	const air_mode_t *m = f->sync_id >= 0x80u ? &pkt_air_gfsk4800 : &pkt_air_c4fsk9600;
	uint8_t enc[IL2P_HDR_ENC];
	syms_to_bytes(m, f->hard, sync_syms(m), (f->sync_id & 1u) == SYNC_INVERTED, enc, sizeof(enc));
	int rest = il2p_header(enc, rx->crc, &rx->hdr);
#ifdef PKT_AIR_DEBUG
	printf("head: sync_id %u, header %s:", f->sync_id, rest < 0 ? "BAD" : "ok");
	for (unsigned k = 0; k < 4u * IL2P_HDR_ENC; k++)
		printf("%+d", air_sym_level(air_sym_get(f->hard, (uint16_t)(sync_syms(m) + k))));
	printf("\n");
#endif
	if (rest < 0 || (size_t)rest + IL2P_HDR_ENC > PKT_IL2P_ENC_MAX) {
		rx->bad_headers++;
		if (pkt_cap_trigger != NULL)
			pkt_cap_trigger();	// a bench capture of the live input around it (pkt_cap.c, CONFIG_AIR_RAW)
		return 0;
	}
	rx->syncs++;
	return (uint16_t)(sync_syms(m) + (IL2P_HDR_ENC + (unsigned)rest) * syms_per_byte(m));
}

static void rx_frame(const air_frame_t *f, void *ctx)
{
	pkt_air_rx_t *rx = ctx;
	const air_mode_t *m = f->sync_id >= 0x80u ? &pkt_air_gfsk4800 : &pkt_air_c4fsk9600;
	bool inv = (f->sync_id & 1u) == SYNC_INVERTED;
	unsigned body = rx->hdr.enc_payload + (rx->crc ? IL2P_CRC_BYTES : 0u);
	// Static, not on the stack: this runs on the air provider's task (the DM-32's "dmr" task, 2 KB of stack, which
	// these 1.5 KB plus the RS decoder and the APRS parser overflowed on the radio: a crash on every frame heard).
	// One session at a time, one frame at a time
	static uint8_t enc[PKT_IL2P_ENC_MAX];
	static uint8_t ax25[IL2P_AX25_MAX];
	if ((f->flags & AIR_FRAME_MORE) || f->offset != 0 ||
	    f->nsyms < sync_syms(m) + (IL2P_HDR_ENC + body) * syms_per_byte(m)) {
		rx->bad_frames++;
		return;
	}
	syms_to_bytes(m, f->hard, sync_syms(m) + IL2P_HDR_ENC * syms_per_byte(m), inv, enc, body);
	int fixed = 0;
	int n = il2p_frame(&rx->hdr, enc, rx->crc, ax25, sizeof(ax25), &fixed);
	if (n < 0 || (size_t)n > PKT_AX25_MAX) {
		rx->bad_frames++;
		return;
	}
	rx->frames++;
	rx->fixed += (uint32_t)fixed + rx->hdr.fixed;
	rx->inverted += inv;
	if (rx->frame != NULL) {
		rx->frame(ax25, (size_t)n, rx->ctx);
	}
}

static void rx_lost(void *ctx)
{
	(void)ctx;
}

void pkt_air_rx_init(pkt_air_rx_t *rx, void (*frame)(const uint8_t *ax25, size_t n, void *ctx), void *ctx)
{
	memset(rx, 0, sizeof(*rx));
	rx->frame = frame;
	rx->ctx = ctx;
	rx->crc = true;
}

#define UNIT_C4FSK	(PKT_C4FSK_SYNC_SYMS + 4u * PKT_IL2P_ENC_MAX)
#define UNIT_GFSK	(PKT_GFSK_SYNC_SYMS + 8u * PKT_IL2P_ENC_MAX)

const air_mode_t pkt_air_c4fsk9600 = {
	.name = "C4FSK 9600",
	.profile = {
		.sym_rate = 4800,
		.levels = 4,
		.shape = AIR_SHAPE_GAUSS,
		.shape_param = 60,		// NinoTNC: Gaussian BT 0.6
		.dev_outer_hz = 2500,		// NinoTNC's target (inner 833 Hz)
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_12K5,
		.sync_every_syms = 0,		// no 24-symbol pattern: the sync is 16
		.sync_any_syms = UNIT_C4FSK,	// one sync a frame, frames back to back
		.idle = PREAMBLE,
		.nsyncs = 2,
		.sync = {
			{ .id = SYNC_NORMAL, .nsyms = 16, .max_errs = 1, .frame_at = 0,
			  .syms = { 0x5D, 0x57, 0xDF, 0x7F } },
			{ .id = SYNC_INVERTED, .nsyms = 16, .max_errs = 1, .frame_at = 0,
			  .syms = { 0xF7, 0xFD, 0x75, 0xD5 } },	// every dibit's sign flipped (^ 10)
		},
	},
	.frame_syms = UNIT_C4FSK,
	.head_syms = PKT_C4FSK_SYNC_SYMS + 4u * IL2P_HDR_ENC,
	.lost_frames = 1,
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};

const air_mode_t pkt_air_gfsk4800 = {
	.name = "GFSK 4800",
	.profile = {
		.sym_rate = 4800,
		.levels = 2,
		.shape = AIR_SHAPE_GAUSS,
		.shape_param = 50,
		.dev_outer_hz = 1200,		// MSK: baud / 4
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_12K5,
		.sync_every_syms = UNIT_GFSK,	// the 24-bit sync opens every frame
		.sync_any_syms = 0,
		.idle = PREAMBLE,
		.nsyncs = 2,
		.sync = {
			// F15E48, 1 -> 01 (+3), 0 -> 11 (-3). The ids carry 0x80: the hooks tell the modes apart by it
			{ .id = 0x80u | SYNC_NORMAL, .nsyms = 24, .max_errs = 1, .frame_at = 0,
			  .syms = { 0x55, 0xFD, 0xDD, 0x57, 0xDF, 0x7F } },
			{ .id = 0x80u | SYNC_INVERTED, .nsyms = 24, .max_errs = 1, .frame_at = 0,
			  .syms = { 0xFF, 0x57, 0x77, 0xFD, 0x75, 0xD5 } },
		},
	},
	.frame_syms = UNIT_GFSK,
	.head_syms = PKT_GFSK_SYNC_SYMS + 8u * IL2P_HDR_ENC,
	.lost_frames = 1,
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};

// C4FSK 19200 (NinoTNC mode 1): mode 3's framing twice as fast (the receive hooks are mode 3's). NinoTNC's outer
// deviation is 5 kHz (inner 1667 Hz); the DM-32's modulator bias stops at about 3.3 kHz, so it sends that (about 3.5 dB
// less at the far end, docs/RX-DIRECT-PLAN.md). A board with more swing would scale this
const air_mode_t pkt_air_c4fsk19200 = {
	.name = "C4FSK 19200",
	.profile = {
		.sym_rate = 9600,
		.levels = 4,
		.shape = AIR_SHAPE_GAUSS,
		.shape_param = 60,
		.dev_outer_hz = 3300,
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_25K,
		.sync_every_syms = 0,
		.sync_any_syms = UNIT_C4FSK,
		.idle = PREAMBLE,
		.nsyncs = 2,
		.sync = {
			{ .id = SYNC_NORMAL, .nsyms = 16, .max_errs = 1, .frame_at = 0,
			  .syms = { 0x5D, 0x57, 0xDF, 0x7F } },
			{ .id = SYNC_INVERTED, .nsyms = 16, .max_errs = 1, .frame_at = 0,
			  .syms = { 0xF7, 0xFD, 0x75, 0xD5 } },
		},
	},
	.frame_syms = UNIT_C4FSK,
	.head_syms = PKT_C4FSK_SYNC_SYMS + 4u * IL2P_HDR_ENC,
	.lost_frames = 1,
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};

// GFSK 9600 (NinoTNC mode 2): mode 4's framing twice as fast (transmit; the receive hooks are mode 4's)
const air_mode_t pkt_air_gfsk9600 = {
	.name = "GFSK 9600",
	.profile = {
		.sym_rate = 9600,
		.levels = 2,
		.shape = AIR_SHAPE_GAUSS,
		.shape_param = 50,
		.dev_outer_hz = 3000,		// the hat's CDEV9 default; G3RUH's usual +-3 kHz
		.timing = AIR_TIMING_CONTINUOUS,
		.bw = RADIO_BW_25K,
		.sync_every_syms = UNIT_GFSK,	// the 24-bit sync opens every frame
		.sync_any_syms = 0,
		.idle = PREAMBLE,
		.nsyncs = 2,
		.sync = {
			// F15E48, 1 -> 01 (+3), 0 -> 11 (-3). The ids carry 0x80: the hooks tell the modes apart by it
			{ .id = 0x80u | SYNC_NORMAL, .nsyms = 24, .max_errs = 1, .frame_at = 0,
			  .syms = { 0x55, 0xFD, 0xDD, 0x57, 0xDF, 0x7F } },
			{ .id = 0x80u | SYNC_INVERTED, .nsyms = 24, .max_errs = 1, .frame_at = 0,
			  .syms = { 0xFF, 0x57, 0x77, 0xFD, 0x75, 0xD5 } },
		},
	},
	.frame_syms = UNIT_GFSK,
	.head_syms = PKT_GFSK_SYNC_SYMS + 8u * IL2P_HDR_ENC,
	.lost_frames = 1,
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};

// --- Transmit ---

typedef struct {
	const air_mode_t *m;
	uint8_t *syms;
	size_t max, n;	// in symbols
	bool full;
} tx_t;

static void put_byte(tx_t *t, uint8_t b)
{
	unsigned k = syms_per_byte(t->m);
	if (t->n + k > t->max) {
		t->full = true;
		return;
	}
	if (four(t->m)) {
		for (unsigned i = 0; i < 4u; i++) {
			sym_put(t->syms, t->n++, (uint8_t)(b >> (6u - 2u * i)));
		}
	} else {
		for (unsigned i = 0; i < 8u; i++) {
			sym_put(t->syms, t->n++, ((b >> (7u - i)) & 1u) ? 0x1u : 0x3u);
		}
	}
}

static void put_sync(tx_t *t)
{
	const air_sync_t *s = &t->m->profile.sync[0];
	if (t->n + s->nsyms > t->max) {
		t->full = true;
		return;
	}
	for (unsigned i = 0; i < s->nsyms; i++) {
		sym_put(t->syms, t->n++, sym_at(s->syms, i));
	}
}

size_t pkt_air_tx_build(const air_mode_t *m, const uint8_t *const *frames, const size_t *lens, unsigned nframes,
			uint16_t preamble_ms, uint8_t *syms, size_t bytes_max)
{
	tx_t t = {m, syms, bytes_max * 4u, 0, false};
	// Preamble: at least 8 bytes (about 7 ms of 2-level, 13 ms of 4-level symbols)
	unsigned pre = (unsigned)(((uint32_t)preamble_ms * m->profile.sym_rate / 1000u + syms_per_byte(m) - 1u) /
				  syms_per_byte(m));
	pre = pre < 8u ? 8u : pre;
	for (unsigned i = 0; i < pre; i++) {
		put_byte(&t, four(m) ? PREAMBLE : PREAMBLE_2L);
	}
	for (unsigned f = 0; f < nframes; f++) {
		uint8_t enc[PKT_IL2P_ENC_MAX];
		if (lens[f] > PKT_AX25_MAX) {
			return 0;
		}
		size_t e = il2p_encode(frames[f], lens[f], true, true, enc, sizeof(enc));
		if (e == 0) {
			return 0;
		}
		put_sync(&t);
		for (size_t i = 0; i < e; i++) {
			put_byte(&t, enc[i]);
		}
		for (unsigned i = 0; i < SPACER_BYTES; i++) {
			put_byte(&t, four(m) ? PREAMBLE : PREAMBLE_2L);
		}
	}
	return t.full ? 0 : t.n;
}
