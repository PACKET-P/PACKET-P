// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// A bench capture of the samples a live receiver's demodulator gets (CONFIG_AIR_RAW or CONFIG_PKT_DIAG builds): a ring
// the driver feeds, frozen a while after a trigger (a frame that failed, or one that decoded), read over the debug
// link. For finding what the live path does that a recording doesn't show.
//
// The ring: CONFIG_AIR_RAW alone, a static one of PKT_CAP_SAMPLES; CONFIG_PKT_DIAG, a buffer handed in by
// pkt_cap_buffer (the board's scratch RAM: seconds of audio the image's own RAM has no room for)
#ifndef PKT_CAP_H
#define PKT_CAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PKT_CAP_SAMPLES	4096u	// 0.5 s at 8 kHz
#define PKT_CAP_AFTER	512u	// samples kept after the trigger (a frame's end: the bit receivers trigger there)

// What froze the capture (pkt_cap_event), and which events may (pkt_cap_arm_on's mask)
enum {
	PKT_CAP_WHY_NONE = 0,
	PKT_CAP_WHY_BAD,		// a framer's frame failed (pkt_cap_trigger: the C4FSK and GFSK framers)
	PKT_CAP_WHY_BAD_HEADER,		// IL2P: a sync, then a header that didn't decode
	PKT_CAP_WHY_BAD_FRAME,		// IL2P: a header, then a payload that didn't
	PKT_CAP_WHY_GOOD,		// IL2P: a frame decoded
	PKT_CAP_WHY_FULL,		// pkt_cap_arm_once's ring filled
};
#define PKT_CAP_ON_BAD	1u	// the BAD kinds
#define PKT_CAP_ON_GOOD	2u

void pkt_cap_arm(void);				// start (again): the ring runs until a failed frame
void pkt_cap_arm_on(uint8_t mask);		// ... until an event in mask (PKT_CAP_ON_*)
void pkt_cap_arm_once(void);			// start (again): one ring's worth from now, then frozen
void pkt_cap_feed(const int16_t *s, size_t n);	// the driver, with every block the demodulator gets
void pkt_cap_trigger(void);			// a frame failed: freeze the "after" samples later
void pkt_cap_event(uint8_t why);		// PKT_CAP_WHY_*: freeze later if armed for it
// Samples from the oldest, off and on; *frozen: the capture is complete. Returns how many were copied
uint16_t pkt_cap_read(uint32_t off, int16_t *out, uint16_t max, bool *frozen);

typedef struct {
	int8_t state;		// -2 off, -1 running, 1 counting down after the trigger, 0 frozen
	uint8_t why;		// PKT_CAP_WHY_*: what froze it (or is freezing it)
	uint8_t mask;		// what may
	uint32_t size;		// the ring's samples (0: no ring)
	uint32_t after;		// kept after a trigger
	uint32_t fed;		// samples fed since the arm (free running)
	uint32_t have;		// held now: offset 0 is sample number fed - have
	uint32_t trig;		// the trigger's sample number (since the arm), when why != NONE
} pkt_cap_info_t;
void pkt_cap_info(pkt_cap_info_t *i);
uint32_t pkt_cap_fed(void);			// samples fed since the arm: a receiver's moment in the capture

// The ring (CONFIG_PKT_DIAG builds only): n samples at buf, after of them kept after a trigger; NULL stops and forgets
// it (the board took the RAM back: no feed writes there afterwards)
void pkt_cap_buffer(int16_t *buf, uint32_t n, uint32_t after);
bool pkt_cap_has_buffer(void);
void pkt_cap_revoke(void);			// pkt_cap_buffer(NULL, ...): hal_system_t.scratch's revoke

#endif
