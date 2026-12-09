#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# pdn-soundmodem's qpsk3600 receiver (catalogue defaults) on the key-up bench's WAVs (make -C tests qpsk-keyup
# WAVDIR=dir): first frames and later frames decoded per WAV, by the K..F. tag at the start of each frame's text.
#   PDN=/path/to/pdn-soundmodem sh tools/qpsk_pdn_keyup.sh dir
set -eu
DIR=$1
[ -n "${PDN:-}" ] || { echo "$0: set PDN= to a built pdn-soundmodem tree" >&2; exit 2; }
export PATH=$HOME/.dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
for f in "$DIR"/ku_*.wav; do
	dotnet "$PDN/tools/Packet.SoundModem.MultiDecode/bin/Release/net10.0/pdn-decode.dll" --modes qpsk3600 "$f" |
		grep -o 'K[0-9][0-9]F[1-4]' | sort -u |
		awk -v f="$(basename "$f" .wav)" '/F1$/ {a++} !/F1$/ {b++} END {printf "%-28s %3d / %3d\n", f, a, b}'
done
