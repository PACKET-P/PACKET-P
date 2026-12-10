#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Two emulated DM-32UVs (dm32dual) and LinBPQ for demo videos (tools/radiovideo.py, tools/demos/bpq-terminal.txt):
# radio A is the station on camera, radio B LinBPQ's KISS TNC, LinBPQ the node M0BPQ (tests/bpq/bpq32.cfg).
# A's UART stays a debug link for radiovideo.py --port socket://127.0.0.1:$PORT_A.
#   emu/bpq_demo.sh            starts everything and waits; Ctrl-C (or kill) stops it all
# Why each setting is there, and how to capture and render: emu/README.md "LinBPQ demo"
# Environment: EMU (dm32dual), FW (the image without .bin/.elf), TOOLS (RadioFoundry's tools), LINBPQ, WORK (LinBPQ's
# folder), PORT_A / PORT_B (the radios' UARTs), BPQ_TELNET / BPQ_HTTP (LinBPQ's own ports), MODE (KISS SETHW, 6)
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/.." && pwd)
EMU=${EMU:-$TOP/build/ci-tools/dm32dual}
FW=${FW:-$TOP/build/rf/build/dm32/rfoundry_dm32}
TOOLS=${TOOLS:-$TOP/build/rf/tools}
LINBPQ=${LINBPQ:-$TOP/build/ci-tools/linbpq}
WORK=${WORK:-$TOP/build/bpq-demo}
PORT_A=${PORT_A:-5601}
PORT_B=${PORT_B:-5602}
BPQ_TELNET=${BPQ_TELNET:-8010}
BPQ_HTTP=${BPQ_HTTP:-8080}
MODE=${MODE:-6}

mkdir -p "$WORK"
# the real-time clock (no idle skip): the radios' timeouts run as on the bench, about 0.3x the wall clock
"$EMU" "$FW.bin" --symbols "$FW.elf" --tcp-a "$PORT_A" --tcp-b "$PORT_B" --no-idle-skip > "$WORK/dm32dual.log" 2>&1 &
EPID=$!
trap 'kill $EPID $BPID 2>/dev/null; exit' INT TERM EXIT
sleep 30		# boot
python3 "$HERE/bpq_demo_setup.py" --a "$PORT_A" --b "$PORT_B" --tools "$TOOLS" --mode "$MODE" || exit 1
# KISSOPTIONS=NOPARAMS: LinBPQ's SLOTTIME frame (C0 03 ..) opens the radio's serial terminal (its 0x03 read as
# Ctrl-C right after a FEND, RadioFoundry aprs_host.c), which then holds KISS: B would pass nothing to LinBPQ
# FRACK / RETRIES: LinBPQ times on the wall clock, the radios run at about 0.3x it, so they answer late by its clock
sed -e "s/^ PROTOCOL=KISS$/ PROTOCOL=KISS\n KISSOPTIONS=NOPARAMS/" -e "s/^ FRACK=.*/ FRACK=20000/" \
	-e "s/^ RETRIES=.*/ RETRIES=10/" -e "s/^ ID=KISS-TCP to link_kiss_peer/ ID=VHF 145.500 AFSK 1200/" \
	-e "s/TCPPORT=8100/TCPPORT=$PORT_B/" -e "s/TCPPORT=8010/TCPPORT=$BPQ_TELNET/" -e "s/HTTPPORT=8080/HTTPPORT=$BPQ_HTTP/" \
	"$TOP/tests/bpq/bpq32.cfg" > "$WORK/bpq32.cfg"
(cd "$WORK" && exec "$LINBPQ") > "$WORK/linbpq.log" 2>&1 &
BPID=$!
echo "ready: radio A on 127.0.0.1:$PORT_A (M0AAA), the node M0BPQ through radio B; logs in $WORK"
wait $EPID
