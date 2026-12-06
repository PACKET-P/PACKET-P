#!/bin/sh
# Clone the reference projects the tests and docs use into ref/ (not committed), each at the commit this work used.
#   tools/fetch-refs.sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p ref
while read -r name url rev; do
	[ -n "$name" ] || continue
	if [ ! -d "ref/$name/.git" ]; then
		git clone -q "$url" "ref/$name"
	fi
	git -C "ref/$name" fetch -q origin "$rev" 2>/dev/null || true
	git -C "ref/$name" checkout -q "$rev"
	echo "ref/$name at $(git -C "ref/$name" rev-parse --short HEAD)"
done <<'LIST'
MMDVM-TNC https://github.com/g4klx/MMDVM-TNC.git a74739d98acd1640cc199a8810c97ea82f2205a5
N9600A-sim https://github.com/ninocarrillo/N9600A-sim 560cddf13e720d3d7a176f91e8caa9f56625a221
QtSoundModem https://github.com/g8bpq/QtSoundModem.git 9cd2735bc97000fb2d46de2a8ee8cfaa0580a34b
const-gen https://github.com/ninocarrillo/const-gen 3b08f524684d21cc1747f0e5838e837f6d85aae3
gfsk-gen https://github.com/ninocarrillo/gfsk-gen be2386c865b1d64662c496dacd73753a3f065ef2
il2p-test https://github.com/ninocarrillo/il2p-test 87145b8e6258b254b2a2727b2cdc2aa27fc2809c
nino-mmdvm https://github.com/ninocarrillo/MMDVM-TNC 57c9f9eb65bfeb6a4deda03f086fef1c544a9c7d
pdn-soundmodem https://github.com/packet-net/pdn-soundmodem.git 9002ba2b33fd8a73f0c8990cc9c56af914182ae8
pymodem https://github.com/ninocarrillo/pymodem 561606b36af6b4d69e50a14c920efa85afd9061b
LIST
