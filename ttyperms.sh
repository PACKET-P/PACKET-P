#!/usr/bin/env bash
# fix-tty-perms.sh: keep /dev/ttyACM* and /dev/ttyUSB* at mode 666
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
    sleep "$INTERVAL"
done

