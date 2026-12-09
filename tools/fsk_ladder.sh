#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Decode ladders for the five FSK modes on the radio's own receive paths (9600G, 9600GI, 19200CI through pkt_gfsk at
# 24 kHz, 4800GI through pkt_gfsk at 8 kHz, 9600CI through the soft modem at 8 kHz): frames decoded against SNR,
# (1) through test_air's channel model, N one-frame bursts a point, and (2) on pdn-soundmodem's own transmissions of
# each mode with noise added, NP noise draws of its 10 frames a point.
#   PDN=/path/to/pdn-soundmodem sh tools/fsk_ladder.sh          (N=100 NP=5 MODES=all by default)
# pdn's modes 0, 2 and 4 come from ref/pdn-soundmodem/samples/pdn; modes 1 and 3 (C4FSK) are rendered once by
# pdn-soundmodem's Samples tool in $PDN (built with c4fsk9600 and c4fsk19200 added) into $PDNOUT.
set -eu
N=${N:-100}
NP=${NP:-5}
MODES=${MODES:-all}
[ -n "${PDN:-}" ] || { echo "$0: set PDN= to a built pdn-soundmodem tree" >&2; exit 2; }
PDNOUT=${PDNOUT:-tests/build/fsk-pdn}
make -s -C tests RUN= build/ladder
mkdir -p "$PDNOUT"
for m in c4fsk19200 c4fsk9600; do
	if ! ls "$PDNOUT"/*-$m-50ms-48k.wav >/dev/null 2>&1; then
		(export PATH=$HOME/.dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1; cd "$PDN" &&
		 dotnet run --project tools/Packet.SoundModem.Samples -c Release --no-build -- "$PDNOUT" --only $m --gap-ms 300 >/dev/null) ||
			echo "pdn $m samples not rendered"
	fi
done
for f in ref/pdn-soundmodem/samples/pdn/pdn-mode0[024]-*.wav; do
	[ -e "$PDNOUT/$(basename "$f")" ] || cp "$f" "$PDNOUT/"
done
nice tests/build/ladder ladder "$N" "$MODES"
nice tests/build/ladder pdn "$PDNOUT" "$NP" "$MODES"
