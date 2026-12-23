#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# build/rf: RadioFoundry at the pin (tools/pin.sh) as a git repo (commit "pin", with FreeRTOS-Kernel at the pin's
# submodule commit), each patches/*.patch applied as a commit, then src/pkt copied in as core/pkt (uncommitted: it is
# ours, not a patch). Edit build/rf, then tools/mkpatch.sh NAME. Also build/rf-pin: the pin's hal/ and core/ unpatched,
# which the packet tests build against (make -C tests RF=../build/rf-pin).
# RadioFoundry comes from $RFOUNDRY_SRC, ../RadioFoundry or a clone in build/upstream (tools/pin.sh rf_repo).
set -eu
cd "$(dirname "$0")/.."
. tools/pin.sh
RF=$(rf_repo)
rm -rf build/rf build/rf-pin && mkdir -p build/rf build/rf-pin
git -C "$RF" archive "$RF_PIN" | tar x -C build/rf
git -C "$RF" archive "$RF_PIN" hal core | tar x -C build/rf-pin
# Submodules come out as empty directories, which the Makefile refuses; only FreeRTOS is used
find build/rf/third_party -mindepth 1 -maxdepth 1 -type d -empty ! -name FreeRTOS-Kernel -delete
freertos_into "$RF" build/rf/third_party/FreeRTOS-Kernel
# The STM32 radios (BOARD=mduv380, the RT3S) also build ST's HAL and CMSIS and TinyUSB
case ${BOARD:-dm32} in
dm32 | dm36) ;;
*)
	for m in stm32f4xx-hal-driver cmsis-device-f4 cmsis-core tinyusb; do
		submodule_into "$RF" third_party/$m build/rf/third_party/$m
	done ;;
esac
cd build/rf
git init -q && git add -A && git -c user.name=b -c user.email=b@b commit -qm pin
# Upstream's fixes later than the pin first (docs/UPSTREAM-STRATEGY.md), so our patches sit on the pin and its fixes
for p in ../../patches/upstream/*.patch ../../patches/*.patch; do
	[ -e "$p" ] || continue
	git apply --index "$p" || { echo "patch $p failed"; exit 1; }
	git -c user.name=b -c user.email=b@b commit -qm "$(basename "$p")"
done
# libil2p (deps/libil2p, a submodule) beside it: IL2P and its bit-stream receiver
[ -f ../../deps/libil2p/src/il2p.c ] || { echo "no deps/libil2p: git submodule update --init deps/libil2p"; exit 1; }
mkdir -p core/pkt && cp ../../src/pkt/*.c ../../src/pkt/*.h ../../deps/libil2p/src/*.c ../../deps/libil2p/src/*.h core/pkt/
echo "build/rf ready: $(git log --oneline | wc -l) commits"
