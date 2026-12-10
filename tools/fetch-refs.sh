#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Clone the reference projects the tests and docs use into ref/ (not committed), each at the commit this work used.
#   tools/fetch-refs.sh [NAME...]    all of them, or only those named (CI: pymodem pdn-soundmodem ax25sdl, what the tests read)
set -eu
cd "$(dirname "$0")/.."
mkdir -p ref
want=" $* "
while read -r name url rev; do
	[ -n "$name" ] || continue
	[ $# -eq 0 ] || case $want in *" $name "*) ;; *) continue ;; esac
	if [ ! -d "ref/$name/.git" ]; then
		git clone -q "$url" "ref/$name"
	fi
	git -C "ref/$name" fetch -q origin "$rev" 2>/dev/null || true
	git -C "ref/$name" checkout -q "$rev"
	echo "ref/$name at $(git -C "ref/$name" rev-parse --short HEAD)"
done <<'LIST'
N9600A-sim https://github.com/ninocarrillo/N9600A-sim 560cddf13e720d3d7a176f91e8caa9f56625a221
ax25sdl https://github.com/packet-net/ax25sdl.git 6b98341e46e02b88a165e5af1a81de338343e019
wps https://github.com/k-ahn2/wps.git 5fd230588eb61e3e32bf127aaf68f0de36840db3
QtSoundModem https://github.com/g8bpq/QtSoundModem.git 9cd2735bc97000fb2d46de2a8ee8cfaa0580a34b
const-gen https://github.com/ninocarrillo/const-gen 3b08f524684d21cc1747f0e5838e837f6d85aae3
gfsk-gen https://github.com/ninocarrillo/gfsk-gen be2386c865b1d64662c496dacd73753a3f065ef2
il2p-test https://github.com/ninocarrillo/il2p-test 87145b8e6258b254b2a2727b2cdc2aa27fc2809c
pdn-soundmodem https://github.com/packet-net/pdn-soundmodem.git 9002ba2b33fd8a73f0c8990cc9c56af914182ae8
pymodem https://github.com/ninocarrillo/pymodem 561606b36af6b4d69e50a14c920efa85afd9061b
LIST
