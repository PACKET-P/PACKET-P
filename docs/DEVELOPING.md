<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Developing PACKET/P

PACKET/P ([github.com/PACKET-P/PACKET-P](https://github.com/PACKET-P/PACKET-P); DM32-packet was its working name, still
used in older notes) is a RadioFoundry derivative for the Baofeng DM-32UV: NinoTNC-compatible
packet modes (SETHW 0-7: 9600G, 19200CI, 9600GI, 9600CI, 4800GI, 3600QI, 1200A, 1200AI), reached through the APRS
stack, the radio's own Terminal, Monitor and mail client, and the KISS / TNC2 serial port. The README is for users;
this page is the map for working on it. The website, [packet-p.github.io](https://packet-p.github.io/) (the user guide
and the browser flasher), is built from its own repository,
[PACKET-P/packet-p.github.io](https://github.com/PACKET-P/packet-p.github.io), from this repository's releases.

## Where things are

- `docs/PLAN.md`: decisions, the mode table, wire facts, architecture and status. Start here.
- `docs/TODO.md`: the work list. Plans and write-ups beside it:
  - `CONNECTED-PACKET-PLAN.md`: connected packet, the TNC behaviour, mail (phases and what each patch did);
  - `UPSTREAM-STRATEGY.md`: how the RadioFoundry pin and the patch series are kept;
  - `RELEASE-AND-TEST-PLAN.md`: CI tiers (host tests, emulators, the hardware bench) and how releases are cut;
  - `BORROWED.md`: code and facts taken from the references, and their licences;
  - `GFSK-ON-THE-RADIO.md`, `C4FSK-SOFT-SHAPING.md`, `QPSK-RECEIVER.md`, `RX-DIRECT-PLAN.md`: how the modes work on
    this radio; `TURNAROUND.md`: transmit-to-receive turnaround against an MMDVM_HS hat; `EYE-DIAGRAMS.md`: each
    mode as transmitted, measured with an RTL-SDR;
  - `APRS-CHAT-PLAN.md`, `DMR-TDD-PLAN.md`, `NETROM-PLAN.md`, `SITE-PLAN.md`: feature plans and notes.
- `src/pkt/`: the mode-neutral packet code (IL2P codec, the modems' receivers, G3RUH framing, the AX.25 link, the
  mail client), built into RadioFoundry as `core/pkt/`.
- `patches/`: the RadioFoundry patch series on the pinned RadioFoundry (352a320e, `PIN` in `tools/prepare.sh`).
- `tests/`: host tests (`make -C tests test`): IL2P against the IL2P draft v0.6 vectors and Nino's pymodem, the
  modes through RadioFoundry's soft modem and framer, interop with pdn-soundmodem's samples, the AX.25 link and the
  mail client against LinBPQ (`tests/bpq`), and CPU counts on the CK803S in QEMU (`tests/csky/run.sh`).
- `splash/`: the boot screen logo; `tools/gen_logo.py` makes `core/ui/splash_logo.h` (patches 0015 and 0068).
- `tools/`: `prepare.sh`, `mkpatch.sh` and `vm.sh` (below); `fetch-refs.sh` clones `ref/`; on-air and bench tools
  (`l2_bpq_air_test.py`, `pkt_channel_test.py`, `qpsk_cap.py`, `eye_plots.py`, `g3ruh_interop.sh` and others, each
  described at its top).
- `ref/` (not committed): third-party references, not built into the image: pdn-soundmodem, Nino's pymodem,
  N9600A-sim, il2p-test, const-gen and gfsk-gen, MMDVM-TNC, QtSoundModem and others. `tools/fetch-refs.sh` clones
  them at the commits used. This project is not clean-room: GPL references may be read, and anything taken from
  them is listed in `docs/BORROWED.md`.
- `build/` (not committed): `build/rf`, images (`build/pNN/`), captures and backups.

## Changing the firmware

1. `tools/prepare.sh` makes `build/rf`: the pin as a git repository, each patch a commit, `src/pkt` copied in as
   `core/pkt`.
2. Edit in `build/rf` (or in `src/pkt`, which `prepare.sh` copies), then `tools/mkpatch.sh NAME` saves the change as
   the next numbered patch. Do this before any build: `build.sh` runs `prepare.sh`, which wipes uncommitted edits
   in `build/rf`.
3. `./build.sh` builds the DM-32UV image on the build VM (`../research/vm/state.env`) in RadioFoundry's toolchain
   container and copies `build/rfoundry_dm32_packet.{bin,elf,map}` back; `FWDIR=/root/other ./build.sh` uses another
   VM directory so two builds can share the VM. The image's switches are in `build.sh`.
4. `tools/vm.sh 'make -C tests test'` runs the host tests on the VM (`VMDIR` likewise). The UI simulator
   (`build/rf/tests/host`, `make uiSimPkt`) draws screens for `docs/screens/`: see `CONNECTED-PACKET-PLAN.md`.

Heavy builds, tests and signal analysis run on the VM, not the workstation.

## Flashing a radio

On a radio already running PACKET/P (or RadioFoundry), from `build/rf`:

    python3 stub/stubtool.py PORT --rfoundry-enter --write-app ../pNN/rfoundry_dm32_packet.bin
    python3 stub/stubtool.py PORT --attach --board dm32 --boot reset

Recovery, if an image doesn't start: hold PTT and SK1 while powering on (update mode, the green LED; pull the
battery first if the firmware keeps the power latched), then
`tools/serial_loader.py --model dm32 IMAGE --port PORT --yes` from `build/rf`.
