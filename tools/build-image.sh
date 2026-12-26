#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Build a radio's image from build/rf (tools/prepare.sh, run first) with PACKET/P's configuration and version stamp.
# BOARD (the environment, or a first argument BOARD=...) picks the radio: dm32 (the DM-32UV, the default) or mduv380
# (the Retevis RT3S / TYT MD-UV380, docs/RT3S-PORT-PLAN.md). The DM-32 uses csky-elf-gcc when it is on PATH, otherwise
# RadioFoundry's toolchain image through docker; the RT3S uses arm-none-eabi-gcc from ~/opt (the development container
# has it), else RadioFoundry's tools/install-arm-toolchain.sh fetches it there. CI runs this; build.sh runs it in
# tools/docker-run.sh's container. Result: build/rfoundry_<board>_packet.{bin,elf,map}
#   tools/build-image.sh [BOARD=mduv380] [RELEASE=v0.1.0] [extra make variables]
# A tag's build passes RELEASE= (tools/release_version.py's names: v0.1.0, v0.1.0b1), which the splash, About and the
# debug link's release= show. PACKETP_GIT and PACKETP_GIT_TIME may be set by the caller (tools/pin.sh).
set -eu
cd "$(dirname "$0")/.."
. tools/pin.sh
case ${1:-} in BOARD=*) BOARD=${1#BOARD=}; shift ;; esac
BOARD=${BOARD:-dm32}
IMAGE=ghcr.io/radiofoundry/rfoundry-csky-gcc15:15.2.0-20261214@sha256:3e889f4f393914899acc634732a4c609a9e216272acc6923eb879afc14089055
# The Arm toolchain RadioFoundry's pin builds the STM32F4 radios with (platform/stm32f4/platform.toml [toolchain]):
# ci/Dockerfile copies it into the development container
ARM_IMAGE=ghcr.io/radiofoundry/rfoundry-arm-ci:15.2.rel1-20261214@sha256:2b2facbbfb982e16c4373ca354703446d1842531abe8e91a7a0983222a1dcc21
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
# Since the RadioFoundry 2bb59fe1 pin, talker alias, radio check / call alert (DMR_SIGNALING) and APRS over DMR are
# parts of DMR and APRS, no longer switches (upstream #1882), so they are built; their rows stay hidden as before.
# YSF out (CONFIG_YSF=n): APRS mode keeps settings bit aprs_flags2 7, which upstream's YSF position took (config.h)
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
CONFIG="CONFIG_PKT=y CONFIG_APRS_CHAT=y CONFIG_P25=n CONFIG_NXDN=n CONFIG_YSF=n CONFIG_LANG_ES=n CONFIG_DUAL_WATCH=n CONFIG_STUB_ENTRY=y \
CONFIG_HOTSPOT=n CONFIG_SFR=n CONFIG_SATELLITE_TLE=n CONFIG_BCAST_FM=n CONFIG_PKT_GFSK_SOFT=y CONFIG_PKT_C4_TAP=y CONFIG_CODEC_HOST=n \
CONFIG_DMR_SMS=n CONFIG_DMR_ARS=n CONFIG_DMR_LRRP=n CONFIG_ZONE_SHARE=n \
CONFIG_CONTACT_EDIT=n CONFIG_DMR_PRIVACY=n CONFIG_DMR_EMERGENCY=n CONFIG_DMR_ROAMING=n CONFIG_DMR_TRUNK=n CONFIG_DMR_GPS=n \
CONFIG_APRS_REGION_EU=y CONFIG_SCREEN_STREAM=y CONFIG_APRS_POWER_DEFAULT=4 CONFIG_CLOCK=y CONFIG_PKT_WPS=y CONFIG_PKT_CHAT_TERM=y"
# The RT3S (docs/RT3S-PORT-PLAN.md): no 9600 symbol/s modes (CONFIG_PKT_FAST=n: its FM receive copy is 8 kHz and it has
# no FM-keyed software modulator yet); 4800GI and 9600CI go through the HR_C6000's physical layer, as the core does
# for a board without c4_start. No RTC driver yet: the clock runs from GPS, the CPS or the debug link until power-off.
# RAM (the RT3S has 128 KB + 64 KB CCM, the DM-32 about 280 KB): the USB network keeps TCP and KISS over TCP, without
# SNMP, the web server and web control, rigctl, mDNS, TFTP, USRP (and the host audio buffers with it), the DMR control
# station and the APRS-IS gateway: about 15 KB. WhatsPac's receive buffers in the flash stub's idle staging buffer
# (CONFIG_PKT_WPS_SCRATCH): 6 KB more, and room for a bigger channel list
case $BOARD in
# The pager (CONFIG_PAGER, src/pkt/pkt_pager.h): POCSAG pages received, on the radios it has been tried on
dm32) CC=csky-elf-gcc CONFIG="$CONFIG CONFIG_PAGER=y" ;;
# The DM-36 shares the DM-32's board code, CONFIG and memory plan (patch 0155), and has a Bluetooth module: KISS over
# Bluetooth (CONFIG_PKT_BT, patch 0156, docs/BLUETOOTH.md)
dm36) CC=csky-elf-gcc CONFIG="$CONFIG CONFIG_PKT_BT=y CONFIG_PAGER=y" ;;
mduv380)
	CC=arm-none-eabi-gcc
	CONFIG="$CONFIG CONFIG_PKT_FAST=n CONFIG_SNMP=n CONFIG_NET_HTTP=n CONFIG_NET_WEBCTL=n CONFIG_NET_RIGCTL=n \
CONFIG_MDNS=n CONFIG_TFTP=n CONFIG_NET_USRP=n CONFIG_DMR_CONTROL_STATION=n CONFIG_NET_APRSIS=n CONFIG_PKT_WPS_SCRATCH=y" ;;
# The DM-1701 / RT84 (docs/DM1701-PORT-PLAN.md): the RT3S's board family and its memory, so its build, with AFSK 1200
# only (1200A, 1200AI): we have no such radio to try the other modes on
dm1701)
	CC=arm-none-eabi-gcc
	CONFIG="$(printf %s "$CONFIG" | sed 's/CONFIG_PKT_GFSK_SOFT=y/CONFIG_PKT_GFSK_SOFT=n/; s/CONFIG_PKT_C4_TAP=y/CONFIG_PKT_C4_TAP=n/')"
	CONFIG="$CONFIG CONFIG_PKT_NON_AFSK=n CONFIG_PKT_FAST=n CONFIG_SNMP=n CONFIG_NET_HTTP=n CONFIG_NET_WEBCTL=n CONFIG_NET_RIGCTL=n \
CONFIG_MDNS=n CONFIG_TFTP=n CONFIG_NET_USRP=n CONFIG_DMR_CONTROL_STATION=n CONFIG_NET_APRSIS=n CONFIG_PKT_WPS_SCRATCH=y" ;;
*) echo "build-image: BOARD=$BOARD: dm32, dm36, mduv380 or dm1701" >&2; exit 2 ;;
esac
case ${1:-} in
--print-config) echo "$CONFIG"; exit 0 ;;	# tools/package-release.py runs RadioFoundry's tools/release.py with it
--print-image) echo "$IMAGE"; exit 0 ;;		# the release workflow reads the toolchain's version from it
--print-arm-image) echo "$ARM_IMAGE"; exit 0 ;;	# tools/docker-run.sh builds the development container with it
esac
[ -f build/rf/Makefile ] || { echo "build-image: no build/rf: run tools/prepare.sh first" >&2; exit 1; }

# The version the image shows: PACKET/P's commit, not build/rf's throwaway pin-and-patch commits, and the RadioFoundry
# it is built on (About's Base, the debug link's base=)
packetp_version
BASE="RadioFoundry $(echo "$RF_PIN" | cut -c1-8)"
FIXES=$(ls patches/upstream/*.patch 2>/dev/null | wc -l | tr -d " ")	# fixes taken from later than the pin
[ "$FIXES" = 0 ] || BASE="$BASE +$FIXES fixes"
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
set -- make -s -j"$JOBS" BOARD="$BOARD" $CONFIG "RFOUNDRY_VERSION=$PACKETP_GIT" "RFOUNDRY_GIT_TIME=$PACKETP_GIT_TIME" \
	"RFOUNDRY_BASE=$BASE" "BUILD_SOURCE=$SOURCE" "BUILD_SOURCE_REPO=$REPO" "$@" all size
if [ "$CC" = arm-none-eabi-gcc ]; then
	# RadioFoundry's Makefile looks in ~/opt first (platform/stm32f4/platform.mk)
	ls "$HOME"/opt/arm-gnu-toolchain-*-arm-none-eabi/bin/arm-none-eabi-gcc >/dev/null 2>&1 || command -v "$CC" >/dev/null 2>&1 ||
		build/rf/tools/install-arm-toolchain.sh
	(cd build/rf && "$@")
elif command -v "$CC" >/dev/null 2>&1; then
	(cd build/rf && "$@")
else
	# as the caller's user: files the container writes as root would stop the next build outside it (the release
	# workflow builds the DM-32 here, then the RT3S on the runner, in the same build/rf/build)
	docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD/build/rf:/src" -w /src "$IMAGE" "$@"
fi
for f in bin elf map; do
	cp "build/rf/build/$BOARD/rfoundry_$BOARD.$f" "build/rfoundry_${BOARD}_packet.$f"
done
echo "build-image: $PACKETP_GIT ($BASE, $SOURCE, $BOARD)"
ls -l build/rfoundry_"${BOARD}"_packet.*
