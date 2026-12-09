#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Flash an image to a DM-32UV already running PACKET/P (or RadioFoundry built with CONFIG_STUB_ENTRY=y) over its USB
# serial port, then restart it into the new image. Uses RadioFoundry's stub/stubtool.py from build/rf (tools/prepare.sh
# makes it; nothing is compiled) and needs Python 3 with pyserial.
#   ./flash.sh PORT [IMAGE]       IMAGE: build/rfoundry_dm32_packet.bin (./build.sh, ./get-image.sh) by default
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
IMAGE=${IMAGE:-$PWD/build/rfoundry_dm32_packet.bin}
[ -f "$IMAGE" ] || { echo "flash: no $IMAGE (./build.sh, then ./get-image.sh)" >&2; exit 1; }
[ -f build/rf/stub/stubtool.py ] || tools/prepare.sh >/dev/null
echo "flash: $IMAGE to $PORT"
(cd build/rf && python3 stub/stubtool.py "$PORT" --rfoundry-enter --write-app "$IMAGE" &&
	python3 stub/stubtool.py "$PORT" --attach --board dm32 --boot reset)
