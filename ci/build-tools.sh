#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# The tools the extended tests need (docs/RELEASE-AND-TEST-PLAN.md tier 2), built from source at pinned commits into
# build/ci-tools (or $1). Nothing here is copied into this repository: each tool is fetched from its own and built
# as it is (XuanTie QEMU and LinBPQ are GPL, DM32EMU MIT). .github/workflows/extended.yml keeps the result in the
# Actions cache, keyed on this file and emu/dm32emu-packet.patch, so it rebuilds only when a pin changes.
#   ci/build-tools.sh [DIR]          build what is missing
#   ci/build-tools.sh --apt          print the Ubuntu packages to build and run them
# Result: DIR/qemu-system-cskyv2 and DIR/libinsn.so (tests/csky: Q=, INSN=), DIR/dm32dual (emu/run_dual.sh: EMU=),
# DIR/linbpq (tests/link_bpq.py, tests/mail_bpq.py: LINBPQ=).
set -eu
cd "$(dirname "$0")/.."

# XuanTie's QEMU with target/csky (cpu ck803) and the csky-rust-buildroot patches that make bare-metal ELFs and
# semihosting work (Apache-2.0/MIT patch set, applied as published). The plain ck803 model: the packet code is built
# for ck803s without the DSP extension
QEMU_URL=https://github.com/XUANTIE-RV/qemu.git
QEMU_REV=3287d345c7f5d60d5c8774d90752f5f710744f85
CBR_URL=https://github.com/pmnxis/csky-rust-buildroot.git
CBR_REV=ba8c089e843b132ee257915359c05664afa597f3
# DM32EMU, with emu/dm32emu-packet.patch (packet audio between two emulated radios, emu/README.md)
EMU_URL=https://github.com/SarahRoseLives/DM32EMU.git
EMU_REV=5a4f592
# LinBPQ (M0LTE's tree, with the BBS fix the mail test needs)
BPQ_URL=https://github.com/m0lte/linbpq.git
BPQ_REV=bddf032

APT="git ca-certificates build-essential pkg-config python3 python3-venv ninja-build cmake flex bison \
libglib2.0-dev libpixman-1-dev zlib1g-dev libpaho-mqtt-dev libjansson-dev libminiupnpc-dev libconfig-dev libpcap-dev \
python3-serial python3-yaml"
if [ "${1:-}" = --apt ]; then
	echo "$APT"
	exit 0
fi
OUT=$(mkdir -p "${1:-build/ci-tools}" && cd "${1:-build/ci-tools}" && pwd)
SRC=build/ci-src
mkdir -p "$SRC"
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}

# fetch REPO_URL REV DIR: the commit alone, no history (a short hash is resolved from the branch tips' history)
fetch() {
	rm -rf "$3"
	git init -q "$3"
	git -C "$3" remote add origin "$1"
	if ! git -C "$3" fetch -q --depth 1 origin "$2" 2>/dev/null; then
		git -C "$3" fetch -q --filter=blob:none origin
	fi
	git -C "$3" checkout -q "$2" 2>/dev/null || git -C "$3" checkout -q FETCH_HEAD
}

if [ ! -x "$OUT/qemu-system-cskyv2" ] || [ ! -f "$OUT/libinsn.so" ]; then
	echo "build-tools: QEMU (XuanTie $QEMU_REV)"
	fetch "$QEMU_URL" "$QEMU_REV" "$SRC/qemu"
	fetch "$CBR_URL" "$CBR_REV" "$SRC/csky-rust-buildroot"
	for p in "$SRC"/csky-rust-buildroot/patches/qemu/0*.patch; do
		git -C "$SRC/qemu" apply "$(pwd)/$p"
	done
	mkdir -p "$SRC/qemu/build"
	(cd "$SRC/qemu/build" && ../configure --target-list=cskyv2-softmmu --enable-plugins --disable-werror \
		--disable-docs --disable-tools --disable-guest-agent >/dev/null && ninja -j"$JOBS" qemu-system-cskyv2 &&
		ninja -j"$JOBS" tests/plugin/libinsn.so)
	cp "$SRC/qemu/build/qemu-system-cskyv2" "$SRC/qemu/build/tests/plugin/libinsn.so" "$OUT/"
fi

if [ ! -x "$OUT/dm32dual" ]; then
	echo "build-tools: DM32EMU ($EMU_REV) with emu/dm32emu-packet.patch"
	fetch "$EMU_URL" "$EMU_REV" "$SRC/DM32EMU"
	git -C "$SRC/DM32EMU" apply "$(pwd)/emu/dm32emu-packet.patch"
	cmake -S "$SRC/DM32EMU" -B "$SRC/DM32EMU/build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
	ninja -C "$SRC/DM32EMU/build" -j"$JOBS" dm32dual
	cp "$SRC/DM32EMU/build/dm32dual" "$OUT/"
fi

if [ ! -x "$OUT/linbpq" ]; then
	echo "build-tools: LinBPQ ($BPQ_REV)"
	fetch "$BPQ_URL" "$BPQ_REV" "$SRC/linbpq"
	make -C "$SRC/linbpq" -j"$JOBS" >/dev/null
	cp "$SRC/linbpq/linbpq" "$OUT/"
fi
ls -l "$OUT"
