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
  - `APRS-CHAT-PLAN.md`, `DMR-TDD-PLAN.md`, `NETROM-PLAN.md`, `SITE-PLAN.md`: feature plans and notes;
  - `RT3S-PORT-PLAN.md`: PACKET/P on the Retevis RT3S (TYT MD-UV380), branch `rt3s`.
- `src/pkt/`: the mode-neutral packet code (the modems' receivers, G3RUH framing, the AX.25 link, the mail client),
  built into RadioFoundry as `core/pkt/`.
- `deps/libil2p`: [libil2p](https://github.com/PACKET-P/libil2p), IL2P and its bit-stream receiver, a submodule shared
  with the MMDVM_HS hat firmware. Its `src/` goes into `core/pkt/` beside `src/pkt/`; its own tests (the codec, the
  receiver, and a cross-check against Nino Carrillo's il2p-test) run there. A clone needs
  `git submodule update --init deps/libil2p`; IL2P changes are made in libil2p, then the submodule moves.
- `upstream/RadioFoundry`: the pinned RadioFoundry (352a320e), a submodule. It needn't be checked out (no
  `--recursive` clone): `tools/prepare.sh` reads its commit and fetches what it uses.
- `patches/`: the RadioFoundry patch series on that pin.
- `tests/`: host tests (`make -C tests test`): the modes through RadioFoundry's soft modem and framer, interop with
  pdn-soundmodem's samples, the AX.25 link and the mail client against LinBPQ (`tests/bpq`), and CPU counts on the
  CK803S in QEMU (`tests/csky/run.sh`).
- `splash/`: the boot screen logo; `tools/gen_logo.py` makes `core/ui/splash_logo.h` (patches 0015 and 0068).
- `test.sh`, `build.sh`, `test-image.sh`, `get-image.sh` and `flash.sh`: the round from a change to a radio ([BUILDING.md](BUILDING.md)).
- `tools/`: `prepare.sh`, `build-image.sh`, `mkpatch.sh`, `ci.sh`, `docker-run.sh`, `package-release.py` (below);
  `fetch-refs.sh` clones `ref/`; on-air and bench tools
  (`l2_bpq_air_test.py`, `pkt_channel_test.py`, `qpsk_cap.py`, `eye_plots.py`, `g3ruh_interop.sh` and others, each
  described at its top).
- Not here: the tools that read and write the DM-36's Bluetooth module, and the RP2350 bridge's source, are in
  `dm36-jieli-bt-tools`, a repository of its own.
- `ref/` (not committed): third-party references, not built into the image: pdn-soundmodem, Nino's pymodem,
  N9600A-sim, il2p-test, const-gen and gfsk-gen, MMDVM-TNC, QtSoundModem and others. `tools/fetch-refs.sh` clones
  them at the commits used. This project is not clean-room: GPL references may be read, and anything taken from
  them is listed in `docs/BORROWED.md`.
- `.github/workflows/`: `ci.yml` (every push and pull request), `release.yml` (a tag) and `extended.yml` (by hand),
  below; `ci/build-tools.sh` builds the extended tests' tools, `ci/Dockerfile` the development container.
- `build/` (not committed): `build/rf`, `build/rf-pin`, the RadioFoundry and FreeRTOS clones (`build/upstream`),
  images (`build/pNN/`), captures and backups.

## Changing the firmware

1. `tools/prepare.sh` makes `build/rf`: the pin (with FreeRTOS-Kernel at the pin's submodule commit) as a git
   repository, each patch a commit, `src/pkt` copied in as `core/pkt`; and `build/rf-pin`, the pin's `hal/` and
   `core/` unpatched, for the packet tests. The pin is the submodule's commit. RadioFoundry comes from
   `$RFOUNDRY_SRC`, the submodule if it is checked out, a clone beside this one (`../RadioFoundry`) that has the pin,
   or else a blobless clone of github.com/RadioFoundry/RadioFoundry made in `build/upstream`, so nothing outside the
   repository is needed.
2. Edit in `build/rf` (or in `src/pkt`, which `prepare.sh` copies), then `tools/mkpatch.sh NAME` saves the change as
   the next numbered patch. Do this before any build: `build.sh` runs `prepare.sh`, which wipes uncommitted edits
   in `build/rf`.
3. `tools/build-image.sh` builds the DM-32UV image into `build/rfoundry_dm32_packet.{bin,elf,map}`, with
   `csky-elf-gcc` if it is on `PATH`, otherwise in RadioFoundry's toolchain image through docker. The image's switches
   are in it. It stamps the image with this repository's commit (`-dirty` for uncommitted changes) and the
   RadioFoundry base, which About and the debug link's VERSION show (`product=packetp`, `base=`, `git=`); a tag's
   build adds `RELEASE=v0.1.0`.
   `./build.sh` runs `prepare.sh` and `build-image.sh` in the development container (`tools/docker-run.sh`, below)
   and keeps the image on the docker host; `./get-image.sh` downloads it.
4. `tools/ci.sh [STEP...]` runs what CI runs: `checks` (no datasheets, no GPL/AGPL-derived code, SPDX headers, patch
   numbers), `prepare`, `refs` (`ref/pymodem` and `ref/pdn-soundmodem`), `packet-tests` (`make -C tests test
   RF=../build/rf-pin`), `rf-tests` (RadioFoundry's host tests the patches touch) and `image`. It needs git, make, patch, a C
   compiler, Python 3 and zlib's headers, and docker or `csky-elf-gcc` for the image. The UI simulator (`build/rf/tests/host`,
   `make uiSimPkt`) draws screens for `docs/screens/`: see `CONNECTED-PACKET-PLAN.md`.

### The development container

`tools/docker-run.sh 'COMMAND'` runs a command in a fresh container with a copy of the tree, on the local docker or a
build machine over ssh (`tools/get-docker-host`). [BUILDING.md](BUILDING.md) has the whole round: test, build, test
the image, get it, flash it.

## CI and releases

- **CI** (`.github/workflows/ci.yml`): every push to main and every pull request runs `tools/ci.sh` on GitHub's
  hosted runners: the checks and tests in one job, the image in another (uploaded as an artifact).
- **Extended tests** (`.github/workflows/extended.yml`, started by hand for now; `tools/extended.sh` locally): LinBPQ
  interop (the link and the mail client), the receivers' CPU budget on the CK803 in QEMU (`tests/csky/budget.txt`, a
  mode fails 20 % over; after a deliberate change `python3 tests/csky/budget.py --update build/extended/cpu.txt` and
  commit the budget), and two emulated radios in DM32EMU exchanging 1200A, 1200AI and 3600QI frames.
  `ci/build-tools.sh` builds XuanTie QEMU, DM32EMU and LinBPQ from source at their pins (the workflow caches them;
  nothing is published), and `--apt` lists the Ubuntu packages they need.
- **A release is a tag.** Pushing `v0.1.0` (or a beta, `v0.1.0b1`; `tools/release_version.py` in `build/rf` has the
  rule) runs `release.yml`: the tests, then each radio's image with that release name, packaged by
  `tools/package-release.py --board` as `packetp-<board>-<tag>.bin/.json` (`dm32`, the DM-32UV; `mduv380`, the
  RT3S; the manifest the web flasher reads, with the radio's packet modes from `tools/packet_modes.py`), `.elf`,
  `.map`, `LICENSE` and `SHA256SUMS`, in a draft release. Check it on the bench, fill in the notes (settings kept or reset), then publish;
  a beta goes out as a pre-release. The web site's daily build picks up a published release, or at once when the
  repository has a `SITE_DISPATCH_TOKEN` secret (docs/RELEASE-AND-TEST-PLAN.md).

## Flashing a radio

`./flash.sh PORT [IMAGE]`, and recovery: [BUILDING.md](BUILDING.md#5-flash).
