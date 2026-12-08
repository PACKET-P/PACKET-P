#!/bin/sh
# The 9600 GFSK tap receiver's instructions per input sample on the CK803S (QEMU's instruction plugin), IL2P against
# G3RUH, on noise and on G3RUH bursts. On the build VM, after tools/prepare.sh (the RF tree's hdlc.c):
#   VMDIR=/root/packet-g3ruh tools/vm.sh 'sh tests/csky/run.sh'
# Builds in RadioFoundry's toolchain image: pkt_gfsk at -O2 (the firmware's OPT_HOT), the rest -Os. QEMU and the
# plugin are the XuanTie build on the VM (memory notes: csky-emulation); override with Q= and INSN=.
set -eu
cd "$(dirname "$0")/../.."
Q=${Q:-/root/xqemu/build/qemu-system-cskyv2}
INSN=${INSN:-/root/xqemu/build/tests/plugin/libinsn.so}
IMAGE=${IMAGE:-ghcr.io/radiofoundry/rfoundry-csky-gcc14:20261011b}
RF=${RF:-/root/rf}
B=tests/build/csky
rm -rf $B && mkdir -p $B/tree/core/pkt $B/tree/core/aprs
cp src/pkt/*.c src/pkt/*.h $B/tree/core/pkt/
cp "$RF"/core/aprs/hdlc.[ch] "$RF"/core/aprs/ax25.[ch] $B/tree/core/aprs/
# The patches' changes to hdlc (the frame minimum)
for p in $(grep -l '^diff --git a/core/aprs/hdlc\.' patches/*.patch); do
	awk '/^diff --git /{on = ($0 ~ / a\/core\/aprs\/hdlc\.[ch] /)} on' "$p" | patch -s -p1 -d $B/tree
done
cp tests/csky/bench_gfsk.c tests/csky/start.S tests/csky/link.ld $B/
docker run --rm -v "$(pwd)/$B":/b -w /b "$IMAGE" sh -c '
set -e
CF="-mcpu=ck803s -mlittle-endian -mno-high-registers -msoft-float -ffunction-sections -fdata-sections -Itree -Itree/core"
csky-elf-gcc $CF -O2 -c tree/core/pkt/pkt_gfsk.c -o gfsk.o
for f in tree/core/pkt/pkt_g3ruh.c tree/core/pkt/pkt_il2p_rx.c tree/core/pkt/il2p.c tree/core/aprs/hdlc.c tree/core/aprs/ax25.c; do
	csky-elf-gcc $CF -Os -c $f -o $(basename $f .c).o
done
for rx in 0 1 2; do for sig in 0 1; do
	csky-elf-gcc $CF -Os -DRX=$rx -DSIG=$sig -c bench_gfsk.c -o b.o
	csky-elf-gcc $CF -nostartfiles -T link.ld -o bench_${rx}_${sig}.elf start.S b.o gfsk.o pkt_g3ruh.o pkt_il2p_rx.o il2p.o hdlc.o ax25.o -Wl,--gc-sections -lc -lgcc 2>&1 | grep -v RWX || true
done; done
csky-elf-size pkt_g3ruh.o hdlc.o gfsk.o'
for rx in 0 1 2; do for sig in 0 1; do
	"$Q" -M virt -cpu ck803 -display none -monitor none -serial none \
		-semihosting-config enable=on,target=native,userspace=on -plugin "$INSN" -d plugin \
		-D $B/insn_${rx}_${sig}.log -kernel $B/bench_${rx}_${sig}.elf || { echo "RX=$rx SIG=$sig: wrong frame count"; exit 1; }
done; done
python3 - "$B" <<'EOF'
import re, sys
b = sys.argv[1]
n = lambda rx, sig: int(re.findall(r'\d+', open('%s/insn_%d_%d.log' % (b, rx, sig)).read())[-1])
for sig, what in ((0, "noise"), (1, "G3RUH bursts")):
    base = n(0, sig)
    il2p, ruh = (n(1, sig) - base) / 24000.0, (n(2, sig) - base) / 24000.0
    print("%-13s IL2P (9600GI) %6.1f, G3RUH (9600G) %6.1f instructions a 24 kHz sample (%+.1f, %+.1f %%)"
          % (what + ":", il2p, ruh, ruh - il2p, 100.0 * (ruh - il2p) / il2p))
EOF
