#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# QPSK 3600's receiver: instructions per 8 kHz input sample on the CK803S (QEMU's instruction plugin), on bursts and
# on noise, and its RAM (tools/extended.sh cpu runs it after run.sh). pkt_qpsk at -O2 (the firmware's OPT_HOT), the
# rest -Os. QEMU and the plugin as in run.sh
set -eu
cd "$(dirname "$0")/../.."
Q=${Q:-build/ci-tools/qemu-system-cskyv2}
INSN=${INSN:-build/ci-tools/libinsn.so}
IMAGE=${IMAGE:-ghcr.io/radiofoundry/rfoundry-csky-gcc15:15.2.0-20261214@sha256:3e889f4f393914899acc634732a4c609a9e216272acc6923eb879afc14089055}
B=tests/build/csky_qpsk
rm -rf $B && mkdir -p $B/tree/core/pkt
cp src/pkt/*.c src/pkt/*.h deps/libil2p/src/*.c deps/libil2p/src/*.h $B/tree/core/pkt/
cp tests/csky/bench_qpsk.c tests/csky/start.S tests/csky/link.ld $B/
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
csky-elf-gcc $CF -O2 -c tree/core/pkt/pkt_qpsk.c -o qpsk.o
for f in tree/core/pkt/pkt_il2p_rx.c tree/core/pkt/il2p.c; do csky-elf-gcc $CF -Os -c $f -o $(basename $f .c).o; done
for rx in 0 1; do for sig in 0 1; do
	csky-elf-gcc $CF -Os -DRX=$rx -DSIG=$sig -c bench_qpsk.c -o b.o
	csky-elf-gcc $CF -nostartfiles -T link.ld -o bench_${rx}_${sig}.elf start.S b.o qpsk.o pkt_il2p_rx.o il2p.o -Wl,--gc-sections -lc -lgcc 2>&1 | grep -v RWX || true
done; done
csky-elf-size qpsk.o
echo "pkt_qpsk_rx_t: $(printf "#include \"core/pkt/pkt_qpsk.h\"\nchar s[sizeof(pkt_qpsk_rx_t)];\n" | csky-elf-gcc $CF -x c -c - -o sz.o && csky-elf-nm -S sz.o | awk "{print \$2}") bytes"'
for rx in 0 1; do for sig in 0 1; do
	"$Q" -M virt -cpu ck803 -display none -monitor none -serial none \
		-semihosting-config enable=on,target=native,userspace=on -plugin "$INSN" -d plugin \
		-D $B/insn_${rx}_${sig}.log -kernel $B/bench_${rx}_${sig}.elf || { echo "RX=$rx SIG=$sig: wrong frame count"; exit 1; }
done; done
python3 - "$B" <<'PY'
import re, sys
b = sys.argv[1]
n = lambda rx, sig: int(re.findall(r'\d+', open('%s/insn_%d_%d.log' % (b, rx, sig)).read())[-1])
for sig, what in ((0, "noise"), (1, "QPSK bursts")):
    per = (n(1, sig) - n(0, sig)) / 8000.0
    print("%-12s %6.1f instructions an 8 kHz sample: %.1f M/s, %.1f %% of 168 MHz at 4.5 cycles each"
          % (what + ":", per, per * 8000 / 1e6, 100 * per * 8000 * 4.5 / 168e6))
PY
