#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# build/rf: RadioFoundry at the pin as a git repo (commit "pin"), each patches/*.patch applied as a commit, then
# src/pkt copied in as core/pkt (uncommitted: it is ours, not a patch). Edit build/rf, then tools/mkpatch.sh NAME.
set -eu
cd "$(dirname "$0")/.."
PIN=${PIN:-352a320e}
rm -rf build/rf && mkdir -p build/rf
git -C ../RadioFoundry archive $PIN | tar x -C build/rf
# Submodules come out as empty directories, which the Makefile refuses; only FreeRTOS is used (filled on the VM)
find build/rf/third_party -mindepth 1 -maxdepth 1 -type d -empty ! -name FreeRTOS-Kernel -delete
cd build/rf
git init -q && git add -A && git -c user.name=b -c user.email=b@b commit -qm pin
for p in ../../patches/*.patch; do
	[ -e "$p" ] || continue
	git apply --index "$p" || { echo "patch $p failed"; exit 1; }
	git -c user.name=b -c user.email=b@b commit -qm "$(basename "$p")"
done
mkdir -p core/pkt && cp ../../src/pkt/*.c ../../src/pkt/*.h core/pkt/
echo "build/rf ready: $(git log --oneline | wc -l) commits"
