#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# What CI runs (.github/workflows/ci.yml; docs/RELEASE-AND-TEST-PLAN.md tier 1), a step at a time, so a local run is
# the same: tools/ci.sh [STEP...], all of them in order when none is named. Needs sh, git, make, cc, patch and python3;
# the image step docker or csky-elf-gcc (tools/build-image.sh).
#   checks        repository rules: no datasheets, no GPL/AGPL-derived code, SPDX headers, patch numbers
#   prepare       build/rf and build/rf-pin (tools/prepare.sh)
#   refs          the reference clones the packet tests read (tools/fetch-refs.sh pymodem pdn-soundmodem)
#   packet-tests  make -C tests test against build/rf-pin
#   rf-tests      RadioFoundry's host tests that cover what the patches change, on build/rf, and the packet
#                 screens' simulator checks (run-packet-ui)
#   image         tools/build-image.sh, zero warnings, the image's checks, and RadioFoundry's static stack check (every
#                 task's deepest call chain fits its stack with the reserve, docs/dev/stack-check.md there)
# BOARD (the environment: dm32, the default, dm36, or mduv380, the RT3S) picks the radio for prepare and image.
set -eu
cd "$(dirname "$0")/.."
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
STEPS=${*:-checks prepare refs packet-tests rf-tests image}

step_checks() {
	bad=0
	# datasheets are never committed (ADF7021.pdf among them)
	if git ls-files | grep -iE '\.pdf$'; then
		echo "checks: a PDF is tracked (datasheets stay out of the repository)"; bad=1
	fi
	# an MIT repository holds no GPL- or AGPL-derived code (docs/BORROWED.md)
	if git grep -nE '(A?GPL)-derived:' -- src patches tools tests emu ':!tools/ci.sh'; then
		echo "checks: GPL- or AGPL-derived code (docs/BORROWED.md)"; bad=1
	fi
	# every source and script names its licence; data files are covered by REUSE.toml
	# (docs/site-mock is kept as it was made: REUSE.toml covers it)
	missing=$(git ls-files -- '*.c' '*.h' '*.S' '*.ld' '*.py' '*.sh' '*Makefile' '*.mjs' '*.js' ':!docs/site-mock' |
		while read -r f; do grep -q 'SPDX-License-Identifier' "$f" || echo "$f"; done)
	if [ -n "$missing" ]; then
		echo "checks: no SPDX header in:"; echo "$missing"; bad=1
	fi
	# patch numbers are unique (a removed patch may leave a gap)
	dups=$(ls patches/*.patch | sed 's|.*/\([0-9]*\)-.*|\1|' | sort | uniq -d)
	if [ -n "$dups" ]; then
		echo "checks: patch numbers used twice: $dups"; bad=1
	fi
	[ $bad -eq 0 ] && echo "checks: passed"
	return $bad
}

step_prepare() {
	BOARD=${BOARD:-dm32} tools/prepare.sh
}

step_refs() {
	tools/fetch-refs.sh pymodem pdn-soundmodem ax25sdl
}

step_packet_tests() {
	make -C tests -j"$JOBS" test RF="$PWD/build/rf-pin" RUN=
	make -C tests sdl-traces	# the link layer against ax25sdl's golden traces (ref/ax25sdl)
}

# The host tests the patch series touches: APRS and the packet modes (aprsRadioTestPkt and its variants), the radio
# core, the settings layout (a settings_t change), the air interface, the debug link, the codeplug, the UI flows and
# the wall clock (patch 0102), and the codeplug settings area's keys, PACKET/P's too (radioKeysTest, codeplugKvTest,
# pktKeysTest: patch 0118).
# Not the whole suite: nxdnEngineTest and p25TrunkTest don't link with P25/NXDN's soft modem as the patches leave it,
# and check-run expects aprsRadioTestPktDiag in a run group (known, docs/RELEASE-AND-TEST-PLAN.md)
RF_TESTS="aprsTest aprsRadioTest aprsRadioTestPkt aprsRadioTestPktGs aprsRadioTestPktNarrow radioCoreTest settingsTest \
airSoftmodemTest debuglinkTest codeplugTest uiFlowTest clockTest radioKeysTest codeplugKvTest pktKeysTest \
radioTaskTest spiNorTest hrc6000AirTest"
step_rf_tests() {
	make -C build/rf/tests/host -j"$JOBS" $RF_TESTS
	fail=0
	for t in $RF_TESTS; do
		echo "== $t"
		(cd build/rf/tests/host && "./$t") >"build/rf/tests/host/$t.log" 2>&1 || { fail=1; echo "FAILED: $t"; }
		tail -n 3 "build/rf/tests/host/$t.log"
	done
	# The packet build's screens: uiSimPkt scripts with expect: checks (tests/host's run-packet-ui)
	echo "== run-packet-ui"
	make -C build/rf/tests/host -s run-packet-ui >build/rf/tests/host/run-packet-ui.log 2>&1 ||
		{ fail=1; echo "FAILED: run-packet-ui"; }
	tail -n 3 build/rf/tests/host/run-packet-ui.log
	return $fail
}

step_image() {
	tools/build-image.sh BOARD="${BOARD:-dm32}" stack-check 2>&1 | tee build/image.log
	# zero warnings, as RadioFoundry's CI asks (the build's own size checks fail the make above)
	if grep -E 'warning:' build/image.log | grep -v 'registry.json is older'; then
		echo "image: the build has warnings"; return 1
	fi
	# said, not only not failed: the pipe above hides the build's exit status
	if ! grep -q '^stack check .*: every task fits' build/image.log; then
		echo "image: a task may overflow its stack, or the stack check didn't run (above)"; return 1
	fi
	# the size, for the log (the link fails if the image outgrows its flash region)
	size=$(wc -c < "build/rfoundry_${BOARD:-dm32}_packet.bin")
	echo "image: $size bytes"
}

for s in $STEPS; do
	echo "### $s"
	case $s in
	checks) step_checks ;;
	prepare) step_prepare ;;
	refs) step_refs ;;
	packet-tests) step_packet_tests ;;
	rf-tests) step_rf_tests ;;
	image) step_image ;;
	*) echo "ci.sh: no step $s" >&2; exit 2 ;;
	esac
done
