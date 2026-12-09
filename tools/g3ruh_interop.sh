#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# G3RUH (9600 GFSK AX.25, NinoTNC mode 0) against pdn-soundmodem's fsk9600, both ways:
#   PDN=/path/to/pdn-soundmodem sh tools/g3ruh_interop.sh
# Ours -> pdn: test_air's channel model (Gaussian FM, the receive chain to 6.5 kHz, noise) at 48 kHz, 10 distinct
# frames a file at each noise level, through pdn's MultiDecode (and the radio's own receiver on the same files). pdn -> ours: its mode 0 sample (and the demo) through
# the radio's receiver, with noise, is test_g3ruh's (make -C tests test).
# Needs .NET 10 (in ~/.dotnet or on PATH) and pdn-soundmodem built (Release) in $PDN.
set -eu
[ -n "${PDN:-}" ] || { echo "$0: set PDN= to a built pdn-soundmodem tree" >&2; exit 2; }
export PATH=$HOME/.dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
make -s -C tests RUN= build/test_air build/test_g3ruh
out=$(pwd)/tests/build/g3ruh-wav
rm -rf "$out" && mkdir -p "$out"
tests/build/test_air wav "$out" >/dev/null
for f in "$out"/*.wav; do
	n=$(cd "$PDN" && dotnet run --project tools/Packet.SoundModem.MultiDecode -c Release --no-build -- \
		--modes fsk9600 "$f" 2>&1 | grep -c "text  DM-32 G3RUH #" || true)
	m=$(cd tests && build/test_g3ruh "$f" | sed -n 's/.*decoded \([0-9]*\)$/\1/p')
	echo "$(basename "$f"): pdn-soundmodem fsk9600 decoded $n of 10, the radio's receiver (24 kHz) $m"
done
