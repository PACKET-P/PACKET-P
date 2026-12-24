#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Download the image ./build.sh made from the docker host (the packetp-out volume) to build/: rfoundry_dm32_packet.bin,
# .elf (symbols, for crash records) and .map, and build.txt (its build log). ./flash.sh flashes it from there.
# docs/BUILDING.md step 4. tools/get-github-image.sh fetches one GitHub built instead (CI's, or a release).
#   ./get-image.sh [dm32|dm36|mduv380|dm1701]
set -eu
cd "$(dirname "$0")"
[ $# -le 1 ] || { echo "usage: ./get-image.sh [dm32|dm36|mduv380|dm1701]" >&2; exit 2; }
B=${1:-dm32}
case $B in dm32 | dm36 | mduv380 | dm1701) ;; *) echo "get-image: $B: dm32, dm36, mduv380 or dm1701" >&2; exit 2 ;; esac
shift $#
I=build/rfoundry_${B}_packet
F="$I.bin $I.elf $I.map build/build.txt"
for f in $F; do
	set -- "$@" -o "$f"
done
tools/docker-run.sh -n "$@" '[ -f /out/rfoundry_${B}_packet.bin ] || { echo "get-image: no image on the docker host: ./build.sh first" >&2; exit 1; }
	mkdir -p build && cp /out/* build/'
ls -l $F
grep '^build-image: ' build/build.txt || true
