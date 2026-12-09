#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Build the DM-32UV packet image on the build VM (../research/vm/state.env) in RadioFoundry's toolchain container:
# tools/prepare.sh's tree (the pin + patches/ + src/pkt as core/pkt). Result: build/rfoundry_dm32_packet.{bin,elf,map}
#   ./build.sh [extra make variables]
set -eu
cd "$(dirname "$0")"
FREERTOS=3a22924e0a9ddbbc8b0758881c33b3422a5cc20d
IMAGE=ghcr.io/radiofoundry/rfoundry-csky-gcc14:20261011b
VM=../research/vm
HOST=$(sed -n 's/^HOST=//p' $VM/state.env)
FW=${FWDIR:-/root/pkt-fw}	# the VM directory: another one lets two builds share the VM
SSH="ssh -i $VM/key -o UserKnownHostsFile=$VM/kh -o BatchMode=yes root@$HOST"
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
# No codec host (patch 0073): DMR voice off, the stock codec's 83 KB RAM window given back to the image (75 KB of it
# usable: the top 8 KB is the flashing stub's load span); DMR data, APRS over DMR and the packet modes unchanged
CONFIG="CONFIG_PKT=y CONFIG_APRS_CHAT=y CONFIG_P25=n CONFIG_NXDN=n CONFIG_LANG_ES=n CONFIG_DUAL_WATCH=n CONFIG_STUB_ENTRY=y \
CONFIG_HOTSPOT=n CONFIG_SFR=n CONFIG_SATELLITE_TLE=n CONFIG_BCAST_FM=n CONFIG_PKT_GFSK_SOFT=y CONFIG_PKT_C4_TAP=y CONFIG_CODEC_HOST=n \
CONFIG_DMR_SMS=n CONFIG_DMR_ARS=n CONFIG_DMR_LRRP=n CONFIG_DMR_SIGNALING=n CONFIG_ZONE_SHARE=n CONFIG_APRS_DMR=n \
CONFIG_CONTACT_EDIT=n CONFIG_DMR_PRIVACY=n CONFIG_DMR_EMERGENCY=n CONFIG_DMR_ROAMING=n CONFIG_DMR_TRUNK=n CONFIG_DMR_GPS=n \
CONFIG_DMR_TALKER_ALIAS=n CONFIG_APRS_REGION_EU=y"

tools/prepare.sh >/dev/null
tar cz --exclude=.git -C build/rf . | $SSH "rm -rf $FW && mkdir $FW && tar xz -C $FW"
$SSH "set -e
git -C /root/freertos checkout -q $FREERTOS
mkdir -p $FW/third_party && rm -rf $FW/third_party/FreeRTOS-Kernel
cp -r /root/freertos $FW/third_party/FreeRTOS-Kernel
docker run --rm -v $FW:/src -w /src $IMAGE make -s -j\$(nproc) BOARD=dm32 $CONFIG $* all size"
for f in rfoundry_dm32.bin rfoundry_dm32.elf rfoundry_dm32.map; do
	scp -q -i $VM/key -o UserKnownHostsFile=$VM/kh root@$HOST:$FW/build/dm32/$f build/${f%.*}_packet.${f##*.} || true
done
ls -l build/rfoundry_dm32_packet.*
