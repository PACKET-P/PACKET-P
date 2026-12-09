#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# The extended tests (tools/extended.sh: LinBPQ interop, the CPU budget in QEMU, two emulated radios running the
# image) in the development container (tools/docker-run.sh). Logs and the CPU counts come back to build/extended.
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
exec tools/docker-run.sh -o build/extended "tools/ci.sh prepare && tools/extended.sh tools$STEPS"
