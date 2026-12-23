// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// KISS over Bluetooth on the radio (CONFIG_PKT_BT, pkt_bt.h): the one instance, the board's module behind it
// (pkt_bt_board_io), run from the host link task
#ifndef PKT_BT_RADIO_H
#define PKT_BT_RADIO_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#include "debuglink/dl_fmt.h"
#include "pkt/pkt_bt.h"

#if CONFIG_PKT_BT
extern const pkt_bt_io_t pkt_bt_board_io;	// the board's (boards/dm36/bt_dm36.c)
void pkt_bt_service(uint32_t now_ms);		// every pass of the host link task's loop
bool pkt_bt_service_taken(void);		// a central takes the TNC's output (the serial port doesn't)
bool pkt_bt_service_present(void);		// not found absent: Settings > Connections > Bluetooth does something
// The tunnel (pkt_bt.h): the serial port is the module's from the start's reply on, until its end
bool pkt_bt_service_tunnel_start(uint32_t now_ms);
bool pkt_bt_service_tunnel(void);
void pkt_bt_service_tunnel_in(const uint8_t *buf, size_t n, uint32_t now_ms);
size_t pkt_bt_service_tunnel_out(uint8_t *buf, size_t max, uint32_t now_ms);
void pkt_bt_view(dl_text_t *t);			// the debug link's bt.* keys (view pkt_diag)
#else
static inline void pkt_bt_service(uint32_t now_ms) { (void)now_ms; }
static inline bool pkt_bt_service_taken(void) { return false; }
#endif

#endif
