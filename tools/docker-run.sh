#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Run a command in a fresh development container with a copy of this tree: the same Ubuntu 24.04 as CI, with the
# C-SKY toolchain and the test dependencies (ci/Dockerfile).
#   tools/docker-run.sh [-n] [-o PATH]... [-e VAR]... 'COMMAND'
#     tools/docker-run.sh tools/ci.sh
#     tools/docker-run.sh -o build/extended 'tools/ci.sh prepare && tools/extended.sh'
#   -o PATH   copy PATH (relative to the tree, a file or a directory) back here afterwards
#   -e VAR    pass the environment variable VAR through (JOBS is passed when set)
#   -n        don't copy the tree in (a command that needs only /out)
# The docker daemon is the local one, or another machine's: DOCKER_HOST=ssh://host runs it all there over ssh, copying
# the tree in rather than mounting it. Without DOCKER_HOST in the environment, tools/get-docker-host (yours, git
# ignores it: copy tools/get-docker-host.example) is asked for it each run.
# The tree copied is what git knows of: tracked and untracked files that aren't ignored, and .git (for the version
# stamp and tools/ci.sh's checks), not build/ or ref/. Named volumes keep the slow downloads between runs:
# packetp-upstream (the RadioFoundry clone), packetp-ref (tools/fetch-refs.sh) and packetp-ci-tools (ci/build-tools.sh).
# A fourth, packetp-out, is /out: the image ./build.sh made, kept on the docker host for ./test-image.sh and
# ./get-image.sh. Each run has its own container, so runs can share a machine (/out holds the last build on it).
set -eu
cd "$(dirname "$0")/.."
if [ -z "${DOCKER_HOST+x}" ] && [ -e tools/get-docker-host ]; then
	[ -x tools/get-docker-host ] ||
		{ echo "docker-run: tools/get-docker-host isn't executable: chmod +x tools/get-docker-host" >&2; exit 1; }
	DOCKER_HOST=$(tools/get-docker-host) || { echo "docker-run: tools/get-docker-host failed" >&2; exit 1; }
	if [ -n "$DOCKER_HOST" ]; then
		export DOCKER_HOST
		echo "docker-run: docker on $DOCKER_HOST" >&2
	else
		unset DOCKER_HOST
	fi
fi

OUT=
PASS=JOBS
TREE=y
while getopts no:e: opt; do
	case $opt in
	n) TREE= ;;
	o)
		case $OPTARG in /* | *..* | *[!A-Za-z0-9_./-]* | "") echo "docker-run: -o $OPTARG: a path in the tree" >&2; exit 2 ;; esac
		OUT="$OUT $OPTARG" ;;
	e)
		case $OPTARG in *[!A-Za-z0-9_]* | "") echo "docker-run: -e $OPTARG: a variable name" >&2; exit 2 ;; esac
		PASS="$PASS $OPTARG" ;;
	*) exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 1 ] || { echo "usage: tools/docker-run.sh [-n] [-o PATH]... [-e VAR]... 'COMMAND'" >&2; exit 2; }

# The image, named for what it is built from, so a change to either builds a new one
BASE=$(tools/build-image.sh --print-image)
ARM=$(tools/build-image.sh --print-arm-image)
TAG=packetp-dev:$({ cat ci/Dockerfile ci/build-tools.sh; echo "$BASE $ARM"; } | sha256sum | cut -c1-12)
if ! docker image inspect "$TAG" >/dev/null 2>&1; then
	echo "docker-run: building $TAG" >&2
	docker build -q --build-arg "BASE=$BASE" --build-arg "ARM=$ARM" -t "$TAG" ci >&2
fi

ENV=
for v in $PASS; do
	eval "[ -n \"\${$v+x}\" ]" && ENV="$ENV -e $v"
done
# shellcheck disable=SC2086	# ENV is a list of -e VAR words
CID=$(docker create $ENV -v packetp-upstream:/w/build/upstream -v packetp-ref:/w/ref \
	-v packetp-ci-tools:/w/build/ci-tools -v packetp-out:/out -w /w "$TAG" sh -c "$1")
trap 'docker rm -f "$CID" >/dev/null 2>&1' EXIT INT TERM
if [ -n "$TREE" ]; then
	{ git ls-files -z -co --exclude-standard; printf '.git\0'; } | tar --null --ignore-failed-read -T - -c | docker cp - "$CID:/w"
fi
RC=0
docker start -a "$CID" || RC=$?
for p in $OUT; do
	mkdir -p "$(dirname "$p")"
	docker cp "$CID:/w/$p" "$(dirname "$p")/" 2>/dev/null || [ $RC -ne 0 ] || echo "docker-run: no $p to copy back" >&2
done
exit $RC
