#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Run what CI runs (tools/ci.sh) in the development container (tools/docker-run.sh: the local docker, or
# DOCKER_HOST's, from the environment or tools/get-docker-host). docs/BUILDING.md step 1.
#   ./test.sh [STEP...]       all steps by default; tools/ci.sh lists them (checks prepare refs packet-tests ...)
set -eu
cd "$(dirname "$0")"
for a in "$@"; do
	case $a in *[!a-z-]*) echo "test.sh: $a: a tools/ci.sh step name" >&2; exit 2 ;; esac
done
exec tools/docker-run.sh "tools/ci.sh $*"
