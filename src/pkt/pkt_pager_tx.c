// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// POCSAG pages from a test build (pkt_pager_tx.h)
#include "pkt/pkt_pager_tx.h"
#if CONFIG_POCSAG_TX	// the whole file
#include <string.h>
#include "pkt/pkt_pocsag.h"
#include "pkt/pkt_pocsag_tx.h"

const air_mode_t pkt_air_pocsag = {
	.name = "POCSAG",
	.profile = { .sym_rate = PKT_POCSAG_TX_SYM_RATE, .levels = 2, .shape = AIR_SHAPE_GAUSS, .shape_param = 50,
		     .dev_outer_hz = PKT_POCSAG_TX_DEV_HZ, .timing = AIR_TIMING_CONTINUOUS },
};

static uint8_t bits[(PKT_POCSAG_TX_BITS + 7u) / 8u], syms[PKT_POCSAG_TX_BITS];
static uint32_t job_hz, sent;
static uint16_t nsyms;
static uint8_t last = 0xFF;
// The debug link sets waiting, the radio task clears it once the page went or failed: bits and syms are whoever's turn it is
static volatile bool waiting, on_air;

bool pkt_pager_tx_request(uint32_t hz, uint32_t ric, uint8_t func, uint8_t kind, uint16_t baud, const char *text,
			  uint8_t repeat)
{
	static char all[401];
	size_t len = strlen(text), at = 0;
	if (waiting || !pkt_pocsag_baud_ok(baud)) {
		return false;
	}
	for (uint8_t i = 0; i < repeat; i++, at += len) {
		if (at + len >= sizeof(all)) {
			return false;
		}
		memcpy(all + at, text, len);
	}
	all[at] = 0;
	size_t n = pkt_pocsag_tx_bits(ric, func, kind, all, bits, sizeof(bits));
	n = n != 0 ? pkt_pocsag_tx_syms(bits, n, baud, syms, sizeof(syms)) : 0;
	if (n == 0) {
		return false;
	}
	nsyms = (uint16_t)n;
	job_hz = hz;
	last = 0xFF;
	waiting = true;
	return true;
}

bool pkt_pager_tx_pending(void) { return waiting && !on_air; }

bool pkt_pager_tx_take(aprs_rf_job_t *job)
{
	if (!pkt_pager_tx_pending()) {
		return false;
	}
	memset(job, 0, sizeof(*job));
	job->hz = job_hz;
	job->tones = syms;
	job->nsyms = nsyms;
	job->modem = PKT_MODE_POCSAG_TX;
	job->busy_carrier = true;
	on_air = true;
	return true;
}

bool pkt_pager_tx_done(aprs_rf_result_t r)
{
	if (!on_air) {
		return false;
	}
	last = (uint8_t)r;
	sent += r == APRS_RF_SENT;
	on_air = waiting = false;	// one try
	return true;
}

uint32_t pkt_pager_tx_count(uint8_t *l)
{
	*l = last;
	return sent;
}
#endif
