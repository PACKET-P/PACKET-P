// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// For test_pager.c: the little pkt_pager.c needs of the firmware
extern int stub_lock;
#define LOCK()		(stub_lock++)
#define UNLOCK()	(stub_lock--)
