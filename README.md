# DM32-packet

NinoTNC-compatible packet modes (IL2P+CRC: C4FSK 9600, GFSK 4800, QPSK 3600, AFSK 1200 IL2P) for the DM-32UV,
as a RadioFoundry derivative: reached through the APRS stack (messaging, beacons) and the KISS port, with KISS
SETHW mode switching as on a NinoTNC.

- `docs/PLAN.md`: decisions, mode table, wire facts, architecture, status. Start here.
- `docs/CONNECTED-PACKET-PLAN.md`: the next phase (connected packet, TNC, mail). `docs/TURNAROUND.md`: transmit-to-
  receive turnaround measured against an MMDVM_HS hat. `docs/GFSK-ON-THE-RADIO.md`: why GFSK uses the baseband path.
- `src/pkt/`: mode-neutral packet code (IL2P codec, air interface modes), built into RadioFoundry as `core/pkt/`.
- `tests/`: host tests (`make -C tests test`): IL2P against MMDVM-TNC, the baseband modes through RadioFoundry's
  soft modem and framer.
- `patches/`: the RadioFoundry patch series (pinned RadioFoundry 352a320e). `tools/prepare.sh` makes `build/rf` (the
  pin as a git repo, each patch a commit, `src/pkt` copied in); edit there, then `tools/mkpatch.sh NAME`.
- `build.sh`: the DM-32UV image, built on the build VM (`../research/vm/state.env`) in RadioFoundry's toolchain
  container; `tools/vm.sh` runs the host tests there.
- `splash/`: the boot screen logo (`tools/gen_logo.py` makes patch 0015's header).
- `ref/`: third-party references (not ours, not built into the image, not committed): MMDVM-TNC, QtSoundModem,
  pdn-soundmodem, Nino's pymodem and N9600A-sim and friends. `tools/fetch-refs.sh` clones them at the commits used.
- `build/` (not committed): `build/rf`, images, captures and backups.
