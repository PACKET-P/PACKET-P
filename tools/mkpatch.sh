#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# The edits in build/rf since the last patch (core/pkt excluded: that is src/pkt) as patches/NNNN-NAME.patch,
# committed in build/rf so the next one starts from here.
set -eu
cd "$(dirname "$0")/.."
[ $# = 1 ] || { echo "usage: tools/mkpatch.sh NAME"; exit 2; }
# After the highest number, not the count: a removed patch leaves a gap
n=$(ls patches/*.patch 2>/dev/null | sed 's|.*/0*\([0-9]*\)-.*|\1|' | sort -n | tail -1)
n=${n:-0}
out=$(printf 'patches/%04d-%s.patch' $((n + 1)) "$1")
cd build/rf
git add -A -- . ':!core/pkt'
git diff --cached > "../../$out"
[ -s "../../$out" ] || { rm "../../$out"; echo "nothing to patch"; exit 1; }
git -c user.name=b -c user.email=b@b commit -qm "$1"
echo "$out: $(grep -c '^diff' "../../$out") files"
