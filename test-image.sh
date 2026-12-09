#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# The extended tests (tools/extended.sh: LinBPQ interop, the CPU budget in QEMU, two emulated radios running the
# image) in the development container (tools/docker-run.sh). The emulated radios run the image ./build.sh left on the
# docker host (or, with none there, one built for the test). Logs and the CPU counts come back to build/extended.
# docs/BUILDING.md step 3.
#   ./test-image.sh [STEP...]     interop cpu emu by default; the tools step (cached between runs) always comes first
set -eu
cd "$(dirname "$0")"
STEPS=
for a in ${*:-interop cpu emu}; do
	case $a in
	tools) ;;
	interop | cpu | emu) STEPS="$STEPS $a" ;;
	*) echo "test-image.sh: $a: one of interop cpu emu" >&2; exit 2 ;;
	esac
done
# extended.sh's emu step runs build/rf/build/dm32/rfoundry_dm32.bin, building it when it's missing
exec tools/docker-run.sh -o build/extended "tools/ci.sh prepare && if [ -f /out/rfoundry_dm32_packet.bin ]; then
		mkdir -p build/rf/build/dm32 && cp /out/rfoundry_dm32_packet.bin build/rf/build/dm32/rfoundry_dm32.bin &&
		cp /out/rfoundry_dm32_packet.elf build/rf/build/dm32/rfoundry_dm32.elf &&
		echo \"test-image: the image from ./build.sh: \$(grep '^build-image: ' /out/build.txt)\"
	fi && tools/extended.sh tools$STEPS"
