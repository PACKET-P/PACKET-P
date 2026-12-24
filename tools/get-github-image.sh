#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Download an image built on GitHub into build/download/NAME/, ready for ./flash.sh (docs/BUILDING.md step 4: ./get-image.sh fetches your own build instead).
#   tools/get-github-image.sh                CI's image of your current commit (pushed, and its CI run finished)
#   tools/get-github-image.sh COMMIT         CI's image of that commit (7 to 40 hex digits)
#   tools/get-github-image.sh BRANCH         CI's image from the branch's newest successful run (main, a pull request's branch)
#   tools/get-github-image.sh pr/NUMBER      CI's image of that pull request (its newest successful run)
#   tools/get-github-image.sh vX.Y.Z[bN]     that release
#   tools/get-github-image.sh latest         the newest release, betas included
# BOARD=dm36 or BOARD=mduv380 in the environment picks another radio's image than the DM-32UV's (dm32).
# A CI image needs the GitHub CLI, logged in (gh auth login: GitHub only serves artifacts to a signed-in user); a
# release needs only curl. Releases are checked against their SHA256SUMS. PACKETP_REPO=owner/name for a fork.
# A pull request's CI builds the merge of the branch into main, so its image's version is that merge commit.
set -eu
cd "$(dirname "$0")/.."
REPO=${PACKETP_REPO:-PACKET-P/PACKET-P}
WHAT=${1:-HEAD}
BOARD=${BOARD:-dm32}
case $BOARD in dm32 | dm36 | mduv380 | dm1701) ;; *) echo "get-github-image: BOARD=$BOARD: dm32, dm36, mduv380 or dm1701" >&2; exit 2 ;; esac
[ $# -le 1 ] || { echo "usage: tools/get-github-image.sh [COMMIT | BRANCH | pr/NUMBER | vX.Y.Z | latest]" >&2; exit 2; }
case $WHAT in *[!A-Za-z0-9._/-]*) echo "get-github-image: $WHAT: a commit, branch, tag or latest" >&2; exit 2 ;; esac

release() {
	API=https://api.github.com/repos/$REPO/releases
	if [ "$1" = latest ]; then URL="$API?per_page=1"; else URL="$API/tags/$1"; fi
	JSON=$(curl -fsSL -H "Accept: application/vnd.github+json" "$URL") ||
		{ echo "get-github-image: no release $1 in $REPO" >&2; exit 1; }
	# The tag, then each asset's name and download address
	LIST=$(printf '%s' "$JSON" | python3 -c '
import json, sys
r = json.load(sys.stdin)
if isinstance(r, list):
    if not r:
        sys.exit("get-github-image: no releases yet")
    r = r[0]
print(r["tag_name"])
for a in r["assets"]:
    print(a["name"], a["browser_download_url"])') || exit 1
	TAG=$(printf '%s\n' "$LIST" | head -n 1)
	case $TAG in *[!A-Za-z0-9._-]* | .* | "") echo "get-github-image: odd tag name $TAG" >&2; exit 1 ;; esac
	DIR=build/download/$TAG
	mkdir -p "$DIR"
	printf '%s\n' "$LIST" | tail -n +2 | while read -r name url; do
		case $name in */* | .*) continue ;; esac
		curl -fsSL -o "$DIR/$name" "$url"
	done
	if [ -f "$DIR/SHA256SUMS" ]; then
		(cd "$DIR" && sha256sum --quiet -c SHA256SUMS) || { echo "get-github-image: checksums don't match" >&2; exit 1; }
		echo "get-github-image: checksums match SHA256SUMS"
	fi
	BIN=$DIR/packetp-$BOARD-$TAG.bin
}

ci() {
	command -v gh >/dev/null 2>&1 || { echo "get-github-image: CI images need the GitHub CLI (gh), logged in" >&2; exit 1; }
	gh auth status >/dev/null 2>&1 || { echo "get-github-image: gh isn't logged in (gh auth login)" >&2; exit 1; }
	case $1 in
	pr/*)
		N=${1#pr/}
		case $N in "" | *[!0-9]*) echo "get-github-image: $1: pr/ and a pull request number" >&2; exit 2 ;; esac
		B=$(gh pr view "$N" -R "$REPO" --json headRefName -q .headRefName) || exit 1
		set -- "$B"
		;;
	esac
	if [ "$1" = HEAD ] || printf '%s' "$1" | grep -qE '^[0-9a-f]{7,40}$'; then
		SHA=$(git rev-parse --verify -q "$1^{commit}") || { echo "get-github-image: $1: not a commit here (git fetch?)" >&2; exit 1; }
		[ "$1" != HEAD ] || git diff --quiet HEAD -- || echo "get-github-image: note: your tree has uncommitted changes; this is CI's image of $SHA" >&2
		SEL="--commit $SHA"
	else
		SEL="--branch $1"
	fi
	# shellcheck disable=SC2086	# SEL is two words
	RUN=$(gh run list -R "$REPO" --workflow ci.yml $SEL --status success --limit 1 --json databaseId,headSha \
		-q '.[0] | "\(.databaseId) \(.headSha)"')
	[ -n "$RUN" ] || { echo "get-github-image: no successful CI run for $1 in $REPO yet (pushed? still running? gh run list -R $REPO)" >&2; exit 1; }
	ID=${RUN% *}
	SHA=${RUN#* }
	DIR=build/download/$(echo "$SHA" | cut -c1-8)
	rm -rf "./$DIR"
	# the artifact is named for the commit CI built: the pushed commit, or a pull request's merge commit
	gh run download "$ID" -R "$REPO" -p "packetp-$BOARD-*" -D "$DIR"
	BIN=$(find "$DIR" -name "rfoundry_${BOARD}_packet.bin" | head -n 1)
}

case $WHAT in
latest | v[0-9]*) release "$WHAT" ;;
*) ci "$WHAT" ;;
esac
[ -n "$BIN" ] && [ -f "$BIN" ] || { echo "get-github-image: downloaded to $DIR, but no image in it" >&2; exit 1; }
ls -l "$DIR"
case $BOARD in
dm32) echo "get-github-image: flash it with  ./flash.sh PORT $BIN" ;;
dm36) echo "get-github-image: flash it with  BOARD=dm36 ./flash.sh PORT $BIN" ;;
*) echo "get-github-image: the image is $BIN (flash.sh is for the DM-32UV and the DM-36)" ;;
esac
