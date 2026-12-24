#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Build the DM-32UV image (or the RT3S's with BOARD=mduv380, docs/RT3S-PORT-PLAN.md) in the development container (tools/docker-run.sh: the local docker, or DOCKER_HOST's,
# from the environment or tools/get-docker-host). The image stays on the docker host, in the packetp-out volume, for
# ./test-image.sh to test and ./get-image.sh to download (docs/BUILDING.md has the whole round).
#   ./build.sh [BOARD=dm36|mduv380|dm1701] [RELEASE=v0.1.0] [extra make variables]
# Without docker: tools/prepare.sh && tools/build-image.sh, with csky-elf-gcc on PATH (the configuration and the make
# line live in tools/build-image.sh; CI runs it directly).
set -eu
cd "$(dirname "$0")"
B=dm32
for a in "$@"; do
	case $a in *[!A-Za-z0-9_=.,:/+-]*) echo "build.sh: $a: make variables only (NAME=value)" >&2; exit 2 ;; esac
	case $a in BOARD=*) B=${a#BOARD=} ;; *) set -- "$@" "$a" ;; esac
	shift
done
case $B in dm32 | dm36 | mduv380 | dm1701) ;; *) echo "build.sh: BOARD=$B: dm32, dm36, mduv380 or dm1701" >&2; exit 2 ;; esac
I=build/rfoundry_${B}_packet
# build-image.sh's output goes to build/build.txt as well (its last line names the version); the image only exists
# when it succeeded, as the container starts empty
tools/docker-run.sh "BOARD=$B tools/prepare.sh >/dev/null && { tools/build-image.sh BOARD=$B $* 2>&1 | tee build/build.txt; } &&
	[ -f $I.bin ] && rm -rf /out/* && cp $I.bin $I.elf $I.map build/build.txt /out/"
echo "build.sh: the image is kept on the docker host: ./test-image.sh tests it (DM-32), ./get-image.sh $B downloads it"
