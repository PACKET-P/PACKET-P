#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Build the DM-32UV image in the development container (tools/docker-run.sh: the local docker, or DOCKER_HOST's,
# from the environment or tools/get-docker-host) and copy it back: build/rfoundry_dm32_packet.{bin,elf,map}.
# docs/BUILDING.md has the whole round (test, build, test, flash).
#   ./build.sh [RELEASE=v0.1.0] [extra make variables]
# Without docker: tools/prepare.sh && tools/build-image.sh, with csky-elf-gcc on PATH (the configuration and the make
# line live in tools/build-image.sh; CI runs it directly).
set -eu
cd "$(dirname "$0")"
for a in "$@"; do
	case $a in *[!A-Za-z0-9_=.,:/+-]*) echo "build.sh: $a: make variables only (NAME=value)" >&2; exit 2 ;; esac
done
tools/docker-run.sh -o build/rfoundry_dm32_packet.bin -o build/rfoundry_dm32_packet.elf \
	-o build/rfoundry_dm32_packet.map "tools/prepare.sh >/dev/null && tools/build-image.sh $*"
ls -l build/rfoundry_dm32_packet.*
