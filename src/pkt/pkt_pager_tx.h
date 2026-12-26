// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// Test builds only (CONFIG_POCSAG_TX=y, off in every image we release): a POCSAG page sent on request of the debug link
// (tools/pocsag_send.py), so the pager's receiver can be tested between two radios. It goes out as an APRS job does
// (radio_sm.c: carrier sense, the APRS power), its symbols from the software modulator
#ifndef PKT_PAGER_TX_H
#define PKT_PAGER_TX_H

#include "config.h"
#if CONFIG_POCSAG_TX
#include <stdbool.h>
#include <stdint.h>
#include "aprs/aprs.h"
#include "air/air_framer.h"

#define PKT_MODE_POCSAG_TX	0x40u	// aprs_rf_job_t.modem: not a packet mode

extern const air_mode_t pkt_air_pocsag;		// the modulator's figures only (rate, deviation, pulse)
// text repeated `repeat` times. False: a page is still waiting, or this one can't be sent
bool pkt_pager_tx_request(uint32_t hz, uint32_t ric, uint8_t func, uint8_t kind, uint16_t baud, const char *text,
			  uint8_t repeat);
bool pkt_pager_tx_pending(void);
bool pkt_pager_tx_take(aprs_rf_job_t *job);
bool pkt_pager_tx_done(aprs_rf_result_t r);	// true: the job was a page
uint32_t pkt_pager_tx_count(uint8_t *last);	// pages sent, and how the last one ended (aprs_rf_result_t)
#endif
#endif
