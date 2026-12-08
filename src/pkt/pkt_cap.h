// A bench capture of the samples a live receiver's demodulator gets (CONFIG_AIR_RAW builds): a ring the driver feeds,
// frozen a while after a trigger (a frame header that failed), read over the debug link. For finding what the live
// path does that a recording doesn't show
#ifndef PKT_CAP_H
#define PKT_CAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PKT_CAP_SAMPLES	4096u	// 0.5 s at 8 kHz
#define PKT_CAP_AFTER	512u	// samples kept after the trigger (a frame's end: the bit receivers trigger there)

void pkt_cap_arm(void);				// start (again): the ring runs until a trigger
void pkt_cap_arm_once(void);			// start (again): one ring's worth from now, then frozen
void pkt_cap_feed(const int16_t *s, size_t n);	// the driver, with every block the demodulator gets
void pkt_cap_trigger(void);			// a header failed: freeze PKT_CAP_AFTER samples later
// Samples from the oldest, off and on; *frozen: the capture is complete. Returns how many were copied
uint16_t pkt_cap_read(uint32_t off, int16_t *out, uint16_t max, bool *frozen);

#endif
