// A bench capture of a live demodulator's input (pkt_cap.h)
#include "pkt_cap.h"

#include "config.h"

#if CONFIG_AIR_RAW
static int16_t ring[PKT_CAP_SAMPLES];
static uint32_t w;		// samples written (free running)
static volatile int32_t left = -2;	// -2 off, -1 running, > 0 counting down after the trigger, 0 frozen

void pkt_cap_arm(void)
{
	w = 0;
	left = -1;
}

void pkt_cap_arm_once(void)
{
	w = 0;
	left = (int32_t)PKT_CAP_SAMPLES;	// counts down from the first sample: a full ring, then frozen
}

void pkt_cap_feed(const int16_t *s, size_t n)
{
	if (left == -2 || left == 0)
		return;
	for (size_t i = 0; i < n; i++)
		ring[w++ % PKT_CAP_SAMPLES] = s[i];
	if (left > 0) {
		left -= (int32_t)n;
		if (left <= 0)
			left = 0;
	}
}

void pkt_cap_trigger(void)
{
	if (left == -1)
		left = (int32_t)PKT_CAP_AFTER;
}

uint16_t pkt_cap_read(uint32_t off, int16_t *out, uint16_t max, bool *frozen)
{
	*frozen = left == 0;
	uint32_t have = w < PKT_CAP_SAMPLES ? w : PKT_CAP_SAMPLES, start = w - have;
	uint16_t k = 0;
	while (k < max && off + k < have) {
		out[k] = ring[(start + off + k) % PKT_CAP_SAMPLES];
		k++;
	}
	return k;
}
#else
void pkt_cap_arm(void) {}
void pkt_cap_arm_once(void) {}
void pkt_cap_feed(const int16_t *s, size_t n) { (void)s; (void)n; }
void pkt_cap_trigger(void) {}
uint16_t pkt_cap_read(uint32_t off, int16_t *out, uint16_t max, bool *frozen)
{
	(void)off; (void)out; (void)max;
	*frozen = false;
	return 0;
}
#endif
