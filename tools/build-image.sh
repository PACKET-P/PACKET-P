#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Build the DM-32UV image from build/rf (tools/prepare.sh, run first) with PACKET/P's configuration and version stamp.
# Uses csky-elf-gcc when it is on PATH, otherwise RadioFoundry's toolchain image through docker. CI runs this; build.sh
# runs it in tools/docker-run.sh's container. Result: build/rfoundry_dm32_packet.{bin,elf,map}
#   tools/build-image.sh [RELEASE=v0.1.0] [extra make variables]
# A tag's build passes RELEASE= (tools/release_version.py's names: v0.1.0, v0.1.0b1), which the splash, About and the
# debug link's release= show. PACKETP_GIT and PACKETP_GIT_TIME may be set by the caller (tools/pin.sh).
set -eu
cd "$(dirname "$0")/.."
. tools/pin.sh
IMAGE=ghcr.io/radiofoundry/rfoundry-csky-gcc14:20261011b
# The image: packet modes on; P25, NXDN and Spanish out for flash and RAM (the DM-32's RAM is nearly full);
# dual watch out (one receiver: packet listening wants the APRS channel). Room for connected packet
# (docs/CONNECTED-PACKET-PLAN.md phase 0, the user's order): the MMDVM hotspot, the single-frequency repeater,
# satellite tracking and broadcast FM out: 14.2 KB RAM and 85 KB flash back. Network services are next if needed
# 4800 GFSK from the software modulator (CONFIG_PKT_GFSK_SOFT): NinoTNC's +-1200 Hz (baud/4, MSK) and 4.8 kHz
# occupied bandwidth on the SDR (2026-12-08), where the chip's own modulator ran +48 % and 7.2 kHz.
# 9600CI on the tap (CONFIG_PKT_C4_TAP, patch 0072, docs/ADAPTIVE-EQ.md): pkt_gfsk's 4-level receiver with its adaptive
# equalizer, about 8-12 % listening against the soft modem's 20 %. On air against the hat (2026-12-09, p78, after
# c4tap-sync's envelope fix) 23 of 23 frames in three sessions of three, as the soft modem; ./build.sh
# CONFIG_PKT_C4_TAP=n puts the soft modem back
# No DMR messaging or data (user, 2026-12-09): DMR text messages, ARS, LRRP, radio check and call alert, zone sharing and
# APRS over DMR out; IP over DMR stays, as the USB network services (TCP, HTTP, KISS over TCP) are built on it.
# No contacts (user, 2026-12-09): hidden in the UI (patch 0075), their editor out; APRS messages offer the stations
# messaged last instead
# No DMR settings (user, 2026-12-09, patch 0077): privacy, emergency, roaming, Tier III trunking, GPS in calls and
# talker alias out; the DMR-only rows (hotspot, radio checks, call alerts, data services, DMR key functions) hidden.
# APRS starts on Europe's 144.800 (CONFIG_APRS_REGION_EU)
# APRS transmits at 5 W until the user picks a power (CONFIG_APRS_POWER_DEFAULT=4: the DM-32's level 3, 5 W on both
# bands; user, 2026-12-09), not at the channel's
# The debug link's screen stream (CONFIG_SCREEN_STREAM, docs/SCREEN-CAPTURE-PLAN.md): changed rows for tools/screencap.py
# The wall clock (CONFIG_CLOCK, patch 0102, docs/CLOCK-PLAN.md): UTC in the HR_C7000's RTC, set from GPS, the CPS, the
# debug link or Settings > Clock; 24 hours, a time zone and daylight saving; not shown in the status bar (user)
# WhatsPac (CONFIG_PKT_WPS, patch 0105, docs/WHATSPAC-PLAN.md): a WPS session on the connected-mode link, driven over
# the debug link until its screens come (plan phase 5)
# The serial chat client (CONFIG_PKT_CHAT_TERM, patch 0111): Frames (WhatsPac) or APRS Chat on the USB serial port,
# FRAMES or ACHAT at the TNC prompt; plain ASCII or ANSI with a status bar
# No codec host (patch 0073): DMR voice off, the stock codec's 83 KB RAM window given back to the image (75 KB of it
# usable: the top 8 KB is the flashing stub's load span); DMR data, APRS over DMR and the packet modes unchanged
CONFIG="CONFIG_PKT=y CONFIG_APRS_CHAT=y CONFIG_P25=n CONFIG_NXDN=n CONFIG_LANG_ES=n CONFIG_DUAL_WATCH=n CONFIG_STUB_ENTRY=y \
CONFIG_HOTSPOT=n CONFIG_SFR=n CONFIG_SATELLITE_TLE=n CONFIG_BCAST_FM=n CONFIG_PKT_GFSK_SOFT=y CONFIG_PKT_C4_TAP=y CONFIG_CODEC_HOST=n \
CONFIG_DMR_SMS=n CONFIG_DMR_ARS=n CONFIG_DMR_LRRP=n CONFIG_DMR_SIGNALING=n CONFIG_ZONE_SHARE=n CONFIG_APRS_DMR=n \
CONFIG_CONTACT_EDIT=n CONFIG_DMR_PRIVACY=n CONFIG_DMR_EMERGENCY=n CONFIG_DMR_ROAMING=n CONFIG_DMR_TRUNK=n CONFIG_DMR_GPS=n \
CONFIG_DMR_TALKER_ALIAS=n CONFIG_APRS_REGION_EU=y CONFIG_SCREEN_STREAM=y CONFIG_APRS_POWER_DEFAULT=4 CONFIG_CLOCK=y CONFIG_PKT_WPS=y CONFIG_PKT_CHAT_TERM=y"
case ${1:-} in
--print-config) echo "$CONFIG"; exit 0 ;;	# tools/package-release.py runs RadioFoundry's tools/release.py with it
--print-image) echo "$IMAGE"; exit 0 ;;		# the release workflow reads the toolchain's version from it
esac
[ -f build/rf/Makefile ] || { echo "build-image: no build/rf: run tools/prepare.sh first" >&2; exit 1; }

# The version the image shows: PACKET/P's commit, not build/rf's throwaway pin-and-patch commits, and the RadioFoundry
# it is built on (About's Base, the debug link's base=)
packetp_version
BASE="RadioFoundry $(echo "$RF_PIN" | cut -c1-8)"
# Where the build came from (RadioFoundry's tools/build_source.py kinds): our CI on a push or a tag is official, on a
# pull request pr, another repository's CI a fork; anything else local
REPO=PACKET-P/PACKET-P
SOURCE=local
if [ "${GITHUB_ACTIONS:-}" = true ]; then
	case ${GITHUB_EVENT_NAME:-} in
	pull_request*) SOURCE=pr ;;
	*) SOURCE=official ;;
	esac
	[ "${GITHUB_REPOSITORY:-}" = "$REPO" ] || { SOURCE=fork; REPO=${GITHUB_REPOSITORY:-unknown}; }
fi

JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
set -- make -s -j"$JOBS" BOARD=dm32 $CONFIG "RFOUNDRY_VERSION=$PACKETP_GIT" "RFOUNDRY_GIT_TIME=$PACKETP_GIT_TIME" \
	"RFOUNDRY_BASE=$BASE" "BUILD_SOURCE=$SOURCE" "BUILD_SOURCE_REPO=$REPO" "$@" all size
if command -v csky-elf-gcc >/dev/null 2>&1; then
	(cd build/rf && "$@")
else
	docker run --rm -v "$PWD/build/rf:/src" -w /src "$IMAGE" "$@"
fi
for f in bin elf map; do
	cp "build/rf/build/dm32/rfoundry_dm32.$f" "build/rfoundry_dm32_packet.$f"
done
echo "build-image: $PACKETP_GIT ($BASE, $SOURCE)"
ls -l build/rfoundry_dm32_packet.*
