#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# The tap receivers' instructions per input sample on the CK803S (QEMU's instruction plugin): pkt_gfsk as 9600GI,
# 9600G and 19200CI run it at 24 kHz and 4800GI at 8 kHz, on noise and on bursts; and pkt_gfsk_rx_t's size.
#   tools/docker-run.sh 'tools/ci.sh prepare && tools/extended.sh tools cpu'    (or tools/extended.sh cpu where the
#                                                                                 tools are)
# pkt_gfsk at -O2 (the firmware's OPT_HOT), the rest -Os. QEMU and its instruction plugin are XuanTie's, built by
# ci/build-tools.sh into build/ci-tools; override with Q= and INSN=. RF= is RadioFoundry at the pin (tools/prepare.sh).
set -eu
cd "$(dirname "$0")/../.."
Q=${Q:-build/ci-tools/qemu-system-cskyv2}
INSN=${INSN:-build/ci-tools/libinsn.so}
IMAGE=${IMAGE:-ghcr.io/radiofoundry/rfoundry-csky-gcc15:15.2.0-20261214@sha256:3e889f4f393914899acc634732a4c609a9e216272acc6923eb879afc14089055}
RF=${RF:-build/rf-pin}
B=tests/build/csky
rm -rf $B && mkdir -p $B/tree/core/pkt $B/tree/core/aprs
cp src/pkt/*.c src/pkt/*.h deps/libil2p/src/*.c deps/libil2p/src/*.h $B/tree/core/pkt/
cp "$RF"/core/aprs/hdlc.[ch] "$RF"/core/aprs/ax25.[ch] $B/tree/core/aprs/
# The patches' changes to hdlc (the frame minimum)
for p in $(grep -l '^diff --git a/core/aprs/hdlc\.' patches/*.patch); do
	awk '/^diff --git /{on = ($0 ~ / a\/core\/aprs\/hdlc\.[ch] /)} on' "$p" | patch -s -p1 -d $B/tree
done
# 9600CI's soft modem and framer (RX 7) with the patches' changes to core/air, as the firmware builds them
cp -r "$RF"/hal $B/tree/hal
mkdir -p $B/tree/core/dsp && cp -r "$RF"/core/dsp/. $B/tree/core/dsp/
cp -r "$RF"/core/air $B/tree/core/air
for p in $(grep -l '^diff --git a/core/air/' patches/*.patch); do
	awk '/^diff --git /{on = index($0, " a/core/air/") > 0} on' "$p" | patch -s -p1 -d $B/tree
done
cp tests/csky/bench_gfsk.c tests/csky/start.S tests/csky/link.ld $B/
# csky-elf-gcc when it is on PATH (tools/docker-run.sh's container), otherwise RadioFoundry's toolchain image
in_toolchain() {
	if command -v csky-elf-gcc >/dev/null 2>&1; then
		(cd "$B" && "$@")
	else
		docker run --rm -v "$(pwd)/$B":/b -w /b "$IMAGE" "$@"
	fi
}
in_toolchain sh -c '
set -e
CF="-mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float -ffunction-sections -fdata-sections -Itree -Itree/core"
csky-elf-gcc $CF -O2 -c tree/core/pkt/pkt_gfsk.c -o gfsk.o
for f in tree/core/pkt/pkt_g3ruh.c tree/core/pkt/pkt_il2p_rx.c tree/core/pkt/il2p.c tree/core/aprs/hdlc.c tree/core/aprs/ax25.c \
	 tree/core/pkt/pkt_air.c tree/core/air/air_softmodem.c tree/core/air/air_framer.c; do
	csky-elf-gcc $CF -Os -c $f -o $(basename $f .c).o
done
for rx in 0 1 2 3 4 5 6 7; do for sig in 0 1; do
	csky-elf-gcc $CF -Os -DRX=$rx -DSIG=$sig -c bench_gfsk.c -o b.o
	csky-elf-gcc $CF -nostartfiles -T link.ld -o bench_${rx}_${sig}.elf start.S b.o gfsk.o pkt_g3ruh.o pkt_il2p_rx.o il2p.o hdlc.o ax25.o pkt_air.o air_softmodem.o air_framer.o -Wl,--gc-sections -lc -lgcc 2>&1 | grep -v RWX || true
done; done
csky-elf-size pkt_g3ruh.o hdlc.o gfsk.o
echo "pkt_gfsk_rx_t: $(printf "#include \"core/pkt/pkt_gfsk.h\"\nchar s[sizeof(pkt_gfsk_rx_t)];\n" | csky-elf-gcc $CF -x c -c - -o sz.o && csky-elf-nm -S sz.o | awk "{print \$2}") bytes (hex)"'
for rx in 0 1 2 3 4 5 6 7; do for sig in 0 1; do
	"$Q" -M virt -cpu ck803 -display none -monitor none -serial none \
		-semihosting-config enable=on,target=native,userspace=on -plugin "$INSN" -d plugin \
		-D $B/insn_${rx}_${sig}.log -kernel $B/bench_${rx}_${sig}.elf || { echo "RX=$rx SIG=$sig: wrong frame count"; exit 1; }
done; done
python3 - "$B" <<'EOF'
import re, sys
b = sys.argv[1]
n = lambda rx, sig: int(re.findall(r'\d+', open('%s/insn_%d_%d.log' % (b, rx, sig)).read())[-1])
modes = ((1, "9600GI", 0, 24000), (2, "9600G", 0, 24000), (3, "19200CI", 0, 24000), (4, "4800GI", 5, 8000),
         (6, "C4FSK 9600 tap", 5, 8000), (7, "9600CI soft modem", 5, 8000))
for sig, what in ((0, "noise"), (1, "bursts")):
    print("%-7s " % (what + ":") + ", ".join("%s %6.1f" % (name, (n(rx, sig) - n(base, sig)) / float(rate))
                                     for rx, name, base, rate in modes) + "  instructions an input sample")
EOF
