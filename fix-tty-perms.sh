#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# fix-tty-perms.sh: keep /dev/ttyACM* and /dev/ttyUSB* at mode 666, and Raspberry Pi USB devices (vendor 2e8a: the
# RP2350 node in BOOTSEL, for picotool), ST DFU devices (vendor 0483: the RT3S's TYT bootloader, for RadioFoundry's
# flasher) and Realtek RTL-SDR dongles (vendor 0bda, for rtl_sdr) too; WSL runs no udev, so /etc/udev/rules.d/99-pico.rules never applies
# Usage: sudo ./fix-tty-perms.sh [interval_seconds]

INTERVAL=${1:-2}
shopt -s nullglob   # globs with no matches expand to nothing, not the literal pattern

while true; do
    for dev in /dev/ttyACM* /dev/ttyUSB*; do
        [[ -c $dev ]] || continue                  # only character devices
        if [[ $(stat -c %a "$dev") != 666 ]]; then
            chmod 666 "$dev" && echo "$(date '+%F %T') set 666 on $dev"
        fi
    done
    for v in /sys/bus/usb/devices/*/idVendor; do
        vid=$(cat "$v" 2>/dev/null)
        [[ $vid == 2e8a || $vid == 0483 || $vid == 0bda ]] || continue
        d=${v%/idVendor}
        node=$(printf '/dev/bus/usb/%03d/%03d' "$(cat "$d/busnum")" "$(cat "$d/devnum")")
        if [[ -c $node && $(stat -c %a "$node") != 666 ]]; then
            chmod 666 "$node" && echo "$(date '+%F %T') set 666 on $node ($vid:$(cat "$d/idProduct"))"
        fi
    done
    sleep "$INTERVAL"
done

