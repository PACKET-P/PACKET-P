#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# pdn-soundmodem's qpsk3600 receiver (catalogue defaults: differential, three timing phases) on the QPSK channel
# bench's audio: frames decoded per WAV, as tests/test_qpsk_channel.c's sweep tables lay them out.
#   make -C tests qpsk-sweep WAVDIR=$PWD/tests/build/qpsk-wav && PDN=... sh tools/qpsk_pdn.sh tests/build/qpsk-wav
# PDN: a built pdn-soundmodem tree (tools/Packet.SoundModem.MultiDecode built Release)
set -eu
DIR=$1
[ -n "${PDN:-}" ] || { echo "$0: set PDN= to a built pdn-soundmodem tree" >&2; exit 2; }
export PATH=$HOME/.dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
dotnet "$PDN/tools/Packet.SoundModem.MultiDecode/bin/Release/net10.0/pdn-decode.dll" --modes qpsk3600 --quiet "$DIR"/*.wav |
	awk '/^[^ ].*\.wav / {f = $1} /distinct frame/ {n[f] = $1} /nothing decoded/ {n[f] = 0}
	END {
		printf "pdn-soundmodem qpsk3600:\n  CNR dB   fm-data   fm-mic  fm-meas\n"
		split("05 06 07 08 09 10 11 12 14 16 20 clean", c, " ")
		for (i = 1; i <= 12; i++) {
			printf "  %6s ", c[i]
			split("fm-data fm-mic fm-meas", ch, " ")
			for (j = 1; j <= 3; j++) { k = ch[j] "_" c[i] ".wav"; printf " %8s", (k in n) ? n[k] : "-" }
			printf "\n"
		}
		printf "At CNR 12 dB:                   fm-data   fm-mic\n"
		for (i = 0; i < 9; i++) {
			printf "  v%02d                         ", i
			k = sprintf("v%02d_fm-data.wav", i); printf " %8s", (k in n) ? n[k] : "-"
			k = sprintf("v%02d_fm-mic.wav", i); printf " %8s", (k in n) ? n[k] : "-"
			printf "\n"
		}
	}'
