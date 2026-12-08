#!/bin/sh
# OFDM-FM CPU on the CK803, on the build VM: tools/vm.sh 'tests/csky/ofdm_bench.sh'
# Builds tests/csky/ofdm_bench.c with RadioFoundry's compiler image (as build.sh runs it) for -mcpu=ck803s (what
# RadioFoundry builds: no DSP instructions) and ck803se (the DSP's 32x32->64 multiply), -Os and -O2, and counts
# instructions in XuanTie QEMU (QEMU=..., INSN=... its insn plugin; see the csky-emulation notes for the build:
# XUANTIE-RV/qemu 3287d345 + csky-rust-buildroot patches 0001-0004 + research/csky/qemu-ck803dsp.patch).
set -eu
QEMU=${QEMU:-/root/xqemu/build/qemu-system-cskyv2}
INSN=${INSN:-/root/xqemu/build/tests/plugin/libinsn.so}
IMAGE=${IMAGE:-ghcr.io/radiofoundry/rfoundry-csky-gcc14:20261011b}
H=$(cd "$(dirname "$0")" && pwd)
P=$(cd "$H/../.." && pwd)
B=$H/build
rm -rf "$B" && mkdir -p "$B"
for cpu in ck803s ck803se; do
	for opt in Os O2; do
		for m in 0 1 2 3; do
			docker run --rm -v "$P:/p" -w /p/tests/csky "$IMAGE" sh -c "
				F='-mcpu=$cpu -mlittle-endian -mno-high-registers -msoft-float -$opt -std=c11 -ffunction-sections -fdata-sections -I../../src/pkt -DMODE=$m'
				o=build/o-$cpu-$opt-$m; mkdir -p \$o
				for c in ofdm_bench.c ../../src/pkt/pkt_ofdm.c ../../src/pkt/pkt_ofdm_dsp.c; do
					csky-elf-gcc \$F -c \$c -o \$o/\$(basename \$c .c).o && csky-elf-objcopy -R .csky.attributes \$o/\$(basename \$c .c).o
				done
				csky-elf-gcc -mcpu=ck803s -mlittle-endian -nostartfiles -T link.ld -o build/b-$cpu-$opt-$m.elf start.S \$o/*.o \
					-Wl,--gc-sections -lc -lgcc 2>&1 | grep -v RWX || true"
		done
		docker run --rm -v "$P:/p" -w /p/tests/csky "$IMAGE" csky-elf-size build/b-$cpu-$opt-2.elf | tail -1 | \
			awk -v c=$cpu -v o=$opt '{print c " -" o ": text " $1 " data " $2 " bss " $3}'
	done
done
qcpu() { [ "$1" = ck803se ] && echo ck803dsp || echo ck803; }
for cpu in ck803s ck803se; do
	for opt in Os O2; do
		for m in 0 1 2 3; do
			set +e
			$QEMU -M virt -cpu "$(qcpu $cpu)" -m 512M -display none -monitor none -serial none \
				-semihosting-config enable=on,target=native,userspace=on -plugin "$INSN" -d plugin \
				-D "$B/i-$cpu-$opt-$m.log" -kernel "$B/b-$cpu-$opt-$m.elf"
			echo $? > "$B/rc-$cpu-$opt-$m"
			set -e
		done
		python3 - "$B" $cpu $opt <<'EOF'
import re, sys
b, cpu, opt = sys.argv[1:]
n = lambda m: int(re.findall(r'\d+', open('%s/i-%s-%s-%d.log' % (b, cpu, opt, m)).read())[-1])
rc = open('%s/rc-%s-%s-2' % (b, cpu, opt)).read().strip()
i0, i1, i2, i3 = n(0), n(1), n(2), n(3)
sec = 1.5
tx, rx, hunt = i1 - i0, i2 - i1, i3 - i0
print('%s -%s: frames %s; tx 2 bursts (16 symbols) %.2fM (%.0fk/symbol); rx 1.5 s with them %.2fM = %.2fM/s; '
      'rx noise only %.2fM/s; rx bursts minus search %.2fM (%.2fM/burst)'
      % (cpu, opt, rc, tx / 1e6, tx / 16e3, rx / 1e6, rx / 1e6 / sec, hunt / 1e6 / sec, (rx - hunt) / 1e6,
         (rx - hunt) / 2e6))
EOF
	done
done
# Where the receive goes (ck803s -Os, MODE 2): QEMU's hotblocks plugin by function
HB=${HB:-$(dirname "$INSN")/../../contrib/plugins/libhotblocks.so}
if [ -f "$HB" ]; then
	$QEMU -M virt -cpu ck803 -m 512M -display none -monitor none -serial none \
		-semihosting-config enable=on,target=native,userspace=on -plugin "$HB,hotblocks=1,hotfuncs=16" -d plugin \
		-D "$B/hot.log" -kernel "$B/b-ck803s-Os-2.elf" || true
	sed -n '/^entry/,$p' "$B/hot.log"
fi
