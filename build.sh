#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Build the DM-32UV image on a build machine over ssh: tools/prepare.sh here, then tools/build-image.sh there (the
# configuration and the make line live in it; CI runs it directly). Without a build machine, run
# `tools/prepare.sh && tools/build-image.sh` where docker or csky-elf-gcc is. Result: build/rfoundry_dm32_packet.{bin,elf,map}
#   ./build.sh [RELEASE=v0.1.0] [extra make variables]
# The machine: BUILD_HOST=user@host (and BUILD_SSH_KEY=file), else ../research/vm/state.env, the maintainer's VM
set -eu
cd "$(dirname "$0")"
FW=${FWDIR:-/root/pkt-fw}	# the build machine's directory: another one lets two builds share it
if [ -n "${BUILD_HOST:-}" ]; then
	SSH="ssh -o BatchMode=yes ${BUILD_SSH_KEY:+-i $BUILD_SSH_KEY} $BUILD_HOST"
	SCP="scp -q ${BUILD_SSH_KEY:+-i $BUILD_SSH_KEY}"
	HOST=$BUILD_HOST
else
	VM=../research/vm
	[ -f $VM/state.env ] || { echo "build.sh: set BUILD_HOST=user@host, or run tools/prepare.sh && tools/build-image.sh" >&2; exit 1; }
	HOST=root@$(sed -n 's/^HOST=//p' $VM/state.env)
	SSH="ssh -i $VM/key -o UserKnownHostsFile=$VM/kh -o BatchMode=yes $HOST"
	SCP="scp -q -i $VM/key -o UserKnownHostsFile=$VM/kh"
fi
. tools/pin.sh
tools/prepare.sh >/dev/null
packetp_version		# here, where the git history is; the build machine gets the tree without it
tar cz --exclude=.git build/rf tools/pin.sh tools/build-image.sh | $SSH "rm -rf $FW && mkdir $FW && tar xz -C $FW"
$SSH "cd $FW && PIN='$RF_PIN' PACKETP_GIT='$PACKETP_GIT' PACKETP_GIT_TIME='$PACKETP_GIT_TIME' sh tools/build-image.sh $*"
for f in bin elf map; do
	$SCP "$HOST:$FW/build/rfoundry_dm32_packet.$f" build/ || true
done
ls -l build/rfoundry_dm32_packet.*
