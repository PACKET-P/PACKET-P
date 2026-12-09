#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Start two emulated DM-32UVs on one virtual RF channel (dm32dual from the patched DM32EMU), UART0 of radio A on
# TCP 5601 and radio B on 5602, then run the packet test over both. Run on the build VM.
#   run_dual.sh [MODE...]      default: 6 7 5 4 (AFSK 1200, AFSK 1200 IL2P, QPSK 3600, GFSK 4800)
#   EMU_ARGS=--mic-tone        the idle mic plays the 1 kHz tone (the keyup gap before the FIFO routes)
EMU=${EMU:-/root/DM32EMU/build/dm32dual}
FW=${FW:-/root/pkt-fw/build/dm32}
HERE=$(dirname "$0")
pkill -x dm32dual 2>/dev/null
"$EMU" "$FW/rfoundry_dm32.bin" --symbols "$FW/rfoundry_dm32.elf" --tcp-a 5601 --tcp-b 5602 \
	--stats-every 60 ${EMU_ARGS:-} > "${LOG:-/tmp/dm32dual.log}" 2>&1 &
PID=$!
sleep 25		# boot (the idle skip runs emulated time well ahead of wall time)
python3 "$HERE/pkt_e2e.py" --a 5601 --b 5602 --tools "${TOOLS:-/root/pkt-fw/tools}" ${@:-6 7 5 4}
RC=$?
kill $PID
exit $RC
