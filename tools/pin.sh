# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Sourced by tools/prepare.sh and tools/build-image.sh, from the repository's top directory.
# The RadioFoundry commit PACKET/P is built on (docs/UPSTREAM-STRATEGY.md), where it comes from, and PACKET/P's own
# version stamp.
#
# The pin is the commit the submodule upstream/RadioFoundry records (.gitmodules), read from the index, so the
# submodule needn't be checked out. A re-pin: git update-index --cacheinfo 160000,<commit>,upstream/RadioFoundry (or
# check the new commit out in the submodule and git add it). PIN= overrides it for a trial re-pin, and gives it where
# there's no git (build.sh passes it to the build machine).

RF_PIN=${PIN:-$(git ls-files -s upstream/RadioFoundry 2>/dev/null | awk '$1 == "160000" { print $2 }')}
RF_URL=$(git config -f .gitmodules submodule.upstream/RadioFoundry.url 2>/dev/null ||
	echo https://github.com/RadioFoundry/RadioFoundry.git)

# A RadioFoundry repository holding RF_PIN, as an absolute path: $RFOUNDRY_SRC, else the submodule when it is checked
# out, else a clone beside this one (../RadioFoundry) that has the pin, else a clone of RF_URL in
# build/upstream/RadioFoundry, made or updated here. A blobless clone: git archive fetches the pin's files and no others
rf_repo() {
	[ -n "$RF_PIN" ] || { echo "no RadioFoundry pin: upstream/RadioFoundry isn't in the index (and no PIN=)" >&2; return 1; }
	if [ -n "${RFOUNDRY_SRC:-}" ]; then
		(cd "$RFOUNDRY_SRC" && pwd)
		return
	fi
	if [ -e upstream/RadioFoundry/.git ] && git -C upstream/RadioFoundry cat-file -e "$RF_PIN^{commit}" 2>/dev/null; then
		(cd upstream/RadioFoundry && pwd)
		return
	fi
	if git -C ../RadioFoundry cat-file -e "$RF_PIN^{commit}" 2>/dev/null; then
		(cd ../RadioFoundry && pwd)
		return
	fi
	_d=build/upstream/RadioFoundry
	if [ ! -d "$_d/.git" ]; then
		mkdir -p build/upstream
		git clone -q --filter=blob:none --no-checkout "$RF_URL" "$_d" >&2
	fi
	git -C "$_d" cat-file -e "$RF_PIN^{commit}" 2>/dev/null || git -C "$_d" fetch -q origin "$RF_PIN" >&2
	(cd "$_d" && pwd)
}

# A submodule of RadioFoundry's ($2, e.g. third_party/FreeRTOS-Kernel) at the commit the pin names, unpacked into $3.
# $1 is rf_repo's path. The clone is kept in build/upstream/<its name>
submodule_into() {
	_commit=$(git -C "$1" ls-tree "$RF_PIN" "$2" | awk '{ print $3 }')
	_url=$(git -C "$1" show "$RF_PIN:.gitmodules" |
		awk -v p="$2" '$0 == "[submodule \"" p "\"]" { s = 1; next } /^\[/ { s = 0 } s && $1 == "url" { print $3 }')
	[ -n "$_commit" ] && [ -n "$_url" ] || { echo "no $2 submodule at $RF_PIN" >&2; return 1; }
	_d=build/upstream/$(basename "$2")
	if [ ! -d "$_d/.git" ]; then
		mkdir -p build/upstream
		git clone -q --filter=blob:none --no-checkout "$_url" "$_d" >&2
	fi
	git -C "$_d" cat-file -e "$_commit^{commit}" 2>/dev/null || git -C "$_d" fetch -q origin "$_commit" >&2
	mkdir -p "$3"
	git -C "$_d" archive "$_commit" | tar x -C "$3"
}

# FreeRTOS-Kernel (the only submodule the DM-32 image uses) into $2
freertos_into() {
	submodule_into "$1" third_party/FreeRTOS-Kernel "$2"
}

# PACKET/P's version stamp, unless the caller set it (for a copy of the tree without its git history):
# PACKETP_GIT, this repository's commit (8 digits) with -dirty when what goes into the image (src/, patches/, the
# build scripts) differs from it, and PACKETP_GIT_TIME, the commit's time (a dirty tree's: now)
packetp_version() {
	if [ -z "${PACKETP_GIT:-}" ]; then
		PACKETP_GIT=$(git rev-parse --short=8 HEAD 2>/dev/null || echo unknown)
		if [ "$PACKETP_GIT" != unknown ] && { ! git diff --quiet HEAD -- src patches tools build.sh 2>/dev/null ||
			[ -n "$(git ls-files --others --exclude-standard -- src patches 2>/dev/null)" ]; }; then
			PACKETP_GIT=$PACKETP_GIT-dirty
		fi
	fi
	if [ -z "${PACKETP_GIT_TIME+set}" ]; then
		case $PACKETP_GIT in
		unknown) PACKETP_GIT_TIME= ;;
		*-dirty) PACKETP_GIT_TIME=$(date +%s) ;;
		*) PACKETP_GIT_TIME=$(git log -1 --format=%ct HEAD) ;;
		esac
	fi
	export PACKETP_GIT PACKETP_GIT_TIME
}
