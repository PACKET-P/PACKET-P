#!/bin/sh
# OFDM-FM (src/pkt/pkt_ofdm.c) against pdn-soundmodem's ofdm-fm-6k-fast, on the build VM:
#   tools/vm.sh 'tools/ofdm_interop.sh'
# pdn -> us: its Samples tool renders 10 frames at 48 kHz, tools/ofdm_chan.py takes them to 24 kHz (clean, then
# through impairments), tests/build/ofdm_tool decodes them. us -> pdn: ofdm_tool renders the same 10 frames at 24 kHz,
# ofdm_chan.py takes them to 48 kHz (clean, then impaired), pdn's MultiDecode decodes them.
set -eu
export PATH=$HOME/.dotnet:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1
PDN=${PDN:-/root/pdn/pdn-soundmodem}
O=${O:-/tmp/ofdm-interop}
HERE=$(pwd)
rm -rf "$O" && mkdir -p "$O"
make -s -C tests build/ofdm_tool
TOOL=$HERE/tests/build/ofdm_tool
CHAN="python3 $HERE/tools/ofdm_chan.py"

(cd "$PDN" && dotnet run --project tools/Packet.SoundModem.Samples -c Release --no-build -- "$O/pdn" \
	--only ofdm-fm-6k-fast --gap-ms 300 >/dev/null)
PDNWAV=$(ls "$O"/pdn/*.wav)
echo "== pdn -> us ($(basename "$PDNWAV"))"
pdn_us() {	# name, channel options
	name=$1
	shift
	$CHAN "$PDNWAV" "$O/p-$name.s16" "$@"
	printf '%-36s ' "$name:"
	$TOOL --decode "$O/p-$name.s16" | tail -1 | sed "s|^$O/||"
}
pdn_us clean
pdn_us gain-inv-dc --gain -0.4 --dc 500
pdn_us +20ppm-lpf-30dB --ppm 20 --lpf --snr 30
pdn_us -20ppm-lpf-25dB --ppm -20 --lpf --snr 25 --gain 1.5
pdn_us +20ppm-lpf-20dB --ppm 20 --lpf --snr 20

echo "== us -> pdn"
$TOOL --render "$O/ours.s16" >/dev/null
us_pdn() {
	name=$1
	shift
	$CHAN "$O/ours.s16" "$O/u-$name.wav" "$@"
	printf '%-36s ' "$name:"
	(cd "$PDN" && dotnet run --project tools/Packet.SoundModem.MultiDecode -c Release --no-build -- \
		--modes ofdm-fm-6k-fast "$O/u-$name.wav" || true) > "$O/u-$name.txt"
	grep 'distinct frame' "$O/u-$name.txt" | sed 's/^ *//' || echo "nothing decoded"
}
us_pdn clean
us_pdn +20ppm-lpf-30dB --ppm 20 --lpf --snr 30
us_pdn -20ppm-lpf-25dB --ppm -20 --lpf --snr 25
us_pdn +20ppm-lpf-20dB --ppm 20 --lpf --snr 20

# Random frames 16..400 bytes in keyups of three contiguous bursts, both ways, through the same channels
N=${N:-60}
SEED=${SEED:-12345}
FSX="dotnet fsi $HERE/tools/ofdm_pdn.fsx"
echo "== pdn -> us, $N random frames"
$FSX render "$O/pr.wav" $SEED $N
for ch in "clean" "+20ppm-lpf-25dB --ppm 20 --lpf --snr 25" "-20ppm-lpf-22dB --ppm -20 --lpf --snr 22 --gain -0.5"; do
	set -- $ch
	name=$1
	shift
	$CHAN "$O/pr.wav" "$O/pr-$name.s16" "$@"
	printf '%-36s ' "$name:"
	$TOOL --check "$O/pr-$name.s16" $SEED $N
done
echo "== us -> pdn, $N random frames"
$TOOL --render-random "$O/ur.s16" $SEED $N >/dev/null
for ch in "clean" "+20ppm-lpf-25dB --ppm 20 --lpf --snr 25" "-20ppm-lpf-22dB --ppm -20 --lpf --snr 22 --gain -0.5"; do
	set -- $ch
	name=$1
	shift
	$CHAN "$O/ur.s16" "$O/ur-$name.wav" "$@"
	printf '%-36s ' "$name:"
	$FSX decode "$O/ur-$name.wav" $SEED $N
done

# Weak signals: the same impaired audio (pdn's random frames, +20 ppm, the 6 kHz roll-off, white noise) through our
# receiver at 24 kHz and through pdn's at 48 kHz (the 24 kHz copy taken back up), to compare thresholds
echo "== weak signals, pdn's frames: ours vs pdn's receiver on the same audio"
for snr in ${SNRS:-12 14 16 18}; do
	$CHAN "$O/pr.wav" "$O/w$snr.s16" --ppm 20 --lpf --snr $snr --seed $snr
	$CHAN "$O/w$snr.s16" "$O/w$snr.wav"
	printf '%-8s ours: %-12s pdn: %s\n' "${snr} dB" "$($TOOL --check "$O/w$snr.s16" $SEED $N | cut -d, -f1)" \
		"$($FSX decode "$O/w$snr.wav" $SEED $N | sed 's/pdn decoded //')"
done
