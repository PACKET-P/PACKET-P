#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Flash an image to a DM-32UV (or a DM-36, BOARD=dm36) already running PACKET/P (or RadioFoundry built with
# CONFIG_STUB_ENTRY=y) over its serial port, then restart it into the new image. Uses RadioFoundry's stub/stubtool.py
# from build/rf (tools/prepare.sh makes it; nothing is compiled) and needs Python 3 with pyserial.
#   [BOARD=dm36] ./flash.sh PORT [IMAGE]   IMAGE: build/rfoundry_BOARD_packet.bin (./build.sh, ./get-image.sh) by default
#     BOARD=dm36 ./flash.sh /dev/ttyUSB0
#     ./flash.sh /dev/ttyACM0
#     ./flash.sh /dev/ttyACM0 packetp-dm32-v0.1.0b1.bin
# Only the changed flash sectors are written. Settings and the codeplug stay. Recovery, if an image doesn't start:
# docs/BUILDING.md.
set -eu
[ $# -ge 1 ] && [ $# -le 2 ] || { echo "usage: ./flash.sh PORT [IMAGE]" >&2; exit 2; }
PORT=$1
IMAGE=
[ $# -lt 2 ] || IMAGE=$(realpath -- "$2")	# IMAGE relative to where you are, before the cd
cd "$(dirname "$0")"
BOARD=${BOARD:-dm32}
case $BOARD in dm32 | dm36) ;; *) echo "flash: BOARD=$BOARD: dm32 or dm36 (the RT3S: docs/BUILDING.md)" >&2; exit 2 ;; esac
IMAGE=${IMAGE:-$PWD/build/rfoundry_${BOARD}_packet.bin}
[ -f "$IMAGE" ] || { echo "flash: no $IMAGE (./build.sh, then ./get-image.sh)" >&2; exit 1; }
[ -f build/rf/stub/stubtool.py ] || tools/prepare.sh >/dev/null
echo "flash: $IMAGE to $PORT"
(cd build/rf && python3 stub/stubtool.py "$PORT" --board "$BOARD" --rfoundry-enter --write-app "$IMAGE" &&
	python3 stub/stubtool.py "$PORT" --attach --board "$BOARD" --boot reset)
