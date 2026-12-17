#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# The extended tests (.github/workflows/extended.yml; docs/RELEASE-AND-TEST-PLAN.md tier 2): too slow for every push,
# no hardware. tools/extended.sh [STEP...], all of them in order when none is named. Run tools/ci.sh prepare first.
#   tools     ci/build-tools.sh: XuanTie QEMU, DM32EMU and LinBPQ at their pins, into build/ci-tools ($CI_TOOLS)
#   interop   the AX.25 link, the mail client and the WhatsPac client against LinBPQ's node, its BBS and a WPS behind it
#             (make -C tests interop-bpq interop-node interop-inp3 interop-mail interop-wps; WPS from tools/fetch-refs.sh wps)
#   cpu       the receivers' instructions per sample on the CK803 in QEMU against tests/csky/budget.txt (+20 %)
#   emu       two emulated DM-32UVs in DM32EMU running the image: KISS frames from A to B in 1200A, 1200AI and 3600QI
#             (emu/run_dual.sh). The emulator doesn't model the receive tap or the C4FSK path, so the other modes
#             (4800GI, the 9600 and 19200 modes) stay on the bench (emu/README.md)
#   wps-e2e   WhatsPac on the image: radio A's session through radio B (KISS TNC) to LinBPQ and a real WPS, driven over
#             the debug link (emu/wps_e2e.py)
# Needs what tools/ci.sh does, the packages ci/build-tools.sh --apt lists, and csky-elf-gcc or docker (the toolchain
# image) for cpu and emu. tools/docker-run.sh's container has all of it:
#   tools/docker-run.sh -o build/extended 'tools/ci.sh prepare && tools/extended.sh'
set -eu
cd "$(dirname "$0")/.."
T=$(mkdir -p "${CI_TOOLS:-build/ci-tools}" && cd "${CI_TOOLS:-build/ci-tools}" && pwd)
STEPS=${*:-tools interop cpu emu wps-e2e}
mkdir -p build/extended

for s in $STEPS; do
	echo "### $s"
	case $s in
	tools)
		ci/build-tools.sh "$T"
		;;
	interop)
		tools/fetch-refs.sh wps
		LINBPQ="$T/linbpq" make -C tests interop-bpq interop-node interop-inp3 interop-mail interop-wps
		;;
	cpu)
		Q="$T/qemu-system-cskyv2" INSN="$T/libinsn.so" RF="$PWD/build/rf-pin" sh tests/csky/run.sh | tee build/extended/cpu.txt
		Q="$T/qemu-system-cskyv2" INSN="$T/libinsn.so" RF="$PWD/build/rf-pin" sh tests/csky/run_qpsk.sh | tee -a build/extended/cpu.txt
		python3 tests/csky/budget.py build/extended/cpu.txt
		;;
	emu)
		[ -f build/rf/build/dm32/rfoundry_dm32.bin ] || tools/build-image.sh
		EMU="$T/dm32dual" FW="$PWD/build/rf/build/dm32" TOOLS="$PWD/build/rf/tools" LOG="$PWD/build/extended/dm32dual.log" \
			sh emu/run_dual.sh 6 7 5
		;;
	wps-e2e)
		[ -f build/rf/build/dm32/rfoundry_dm32.bin ] || tools/build-image.sh
		tools/fetch-refs.sh wps
		python3 emu/wps_e2e.py --emu "$T/dm32dual" --fw "$PWD/build/rf/build/dm32/rfoundry_dm32" \
			--tools "$PWD/build/rf/tools" --linbpq "$T/linbpq"
		;;
	*)
		echo "extended.sh: no step $s" >&2
		exit 2
		;;
	esac
done
