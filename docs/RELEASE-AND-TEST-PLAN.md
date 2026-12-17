<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Releases and testing

Status (2026-12-09): tier 1 and the release workflow are built (see "Order of work" for what is done); the rest is
still a plan. The decisions to make are listed at the end.

## Where we are

- **No remote, no tags, no CI.** DM32-packet is a local git repo (main). Every image so far is a `build/pNN*`
  folder, flashed by hand. It will be the public GitHub repo `PACKET-P/PACKET-P` (MIT), and its releases are
  public (user, 2026-12-09).
- **Images don't say what they are.** `build.sh` sends `build/rf` to the VM without its `.git`, so RadioFoundry's
  Makefile stamps the version `unknown`. The current image has `vers RadioFoundry unknown` in it. The crash record's
  build id, the debug link's VERSION and About can't tell p52 from p79. Even if they could, `build/rf`'s commits are
  `prepare.sh`'s throwaway pin-and-patch commits, not DM32-packet's.
- **Tests exist but need the VM.** `tools/vm.sh 'make -C tests test'` runs the host tests. It copies `src`, `tests`,
  `patches` and a hand-picked part of `ref/` to the VM, and puts RadioFoundry at the pin in `/root/rf`. The RF host
  tests on the patched tree (aprsTest, aprsRadioTest, aprsRadioTestPkt, radioCoreTest, settingsTest,
  airSoftmodemTest) are run by hand in `build/rf/tests/host`. Interop (LinBPQ, pdn-soundmodem), CPU counts
  (`tests/csky/run.sh`, XuanTie QEMU) and the emulators (DM32EMU, dm32uv-qemu) only run on the VM, set up by hand.
- **On-air testing is the bench.** The bench is radio 1, radio 2, the MMDVM_HS hat on the RP2350 node, LinBPQ on the
  VM and the RTL-SDR. The scripts are `tools/pkt_channel_test.py`, `tools/l2_bpq_air_test.py` (43 checks) and others.
  Many of the radio-to-radio and per-mode scripts only exist in session scratchpads or
  `research/session-scripts-*`.
- **RadioFoundry already solves most of this for itself:** `.github/workflows/` (ci, pr-tests, nightly, hil,
  release), `tools/ci.sh`, `tools/release_version.py` and `docs/dev/release.md`. We copy its shape where it fits,
  but we don't take its workflows as patches.

## Goals

1. Every push builds the image and runs everything that needs no hardware, on a git host's runners, with no VM.
2. Tests too heavy for every push still run with no hardware, nightly or on demand.
3. The hardware bench is one command with one report. It runs before a release, not on every push.
4. A release is a tag. CI builds it, so it doesn't depend on whatever was in `build/` that day. The image knows its
   own version, and the release carries what someone needs to flash it, check it and decode a crash.

## Testing in three tiers

All CI runs on GitHub Actions' hosted runners. A public repo's standard runners cost nothing and have no minutes
limit. Pull requests from forks get a read-only token and no secrets. No job runs a fork's code with write access to
the repo or its packages.

### Tier 1: every push and pull request (hosted runners, about 10 minutes)

| Step | What | Notes |
|---|---|---|
| prepare | RadioFoundry at the pin, `patches/` applied (`tools/prepare.sh`) | Fails if a patch doesn't apply. The pin comes from the submodule (UPSTREAM-STRATEGY decision 1), or a clone of github.com/RadioFoundry/RadioFoundry at `PIN` until that exists |
| packet tests | `make -C tests test` | Needs `ref/pymodem` and part of `ref/pdn-soundmodem/samples`: `tools/fetch-refs.sh` at its pins, cached by the pin list's hash. `RUN=` (the `setarch -R` default is a WSL workaround) |
| RF host tests | aprsTest, aprsRadioTest, aprsRadioTestPkt, radioCoreTest, settingsTest, airSoftmodemTest on `build/rf` | The settings-layout test (patch 0009) is the one that catches a `settings_t` change |
| image | The `build.sh` make line in `ghcr.io/radiofoundry/rfoundry-csky-gcc14` (public), FreeRTOS at its pin | Zero warnings. Artifacts: `.bin .elf .map` and the size report |
| image checks | RAM free ≥ 6 KB (decided; 9.5 KB today); app region fit; `BIN_CHECK` (patch 0069's lesson: a section missing from the .bin bricked radio 1); the stub span | These numbers are what broke radios before |
| repo checks | No `ADF7021.pdf` or other datasheets; no `GPL-derived:` / `AGPL-derived:` markers without a BORROWED.md row; patch numbering has no gaps or duplicates | Cheap greps |

To make this possible:

- **Split `build.sh` in two.** `tools/build-image.sh` holds the CONFIG line and the make call, and runs wherever the
  toolchain image is. `build.sh` stays the VM wrapper that calls it. CI and the VM then build the same image from
  one CONFIG line.
- **Add `tools/ci.sh [--quick] [--steps ...]`**, as RadioFoundry has, so a local `tools/vm.sh 'tools/ci.sh --quick'`
  runs exactly what CI runs.

### Tier 2: nightly and on demand, no hardware (30-60 minutes)

| Suite | What it proves | Needs |
|---|---|---|
| LinBPQ interop | `make -C tests interop-bpq interop-node interop-inp3 interop-mail`: the AX.25 link, the NET/ROM node and the mail client against LinBPQ | A pinned `linbpq` binary (newer glibc than the laptop; fine on ubuntu-24.04), `tests/bpq` config |
| pdn-soundmodem interop | `tools/g3ruh_interop.sh`, `tools/qpsk_pdn.sh`, `tools/corpus_check.py`: our TX decoded by pdn, pdn's and NinoTNC's audio decoded by us | .NET 10 and pdn-soundmodem at its `fetch-refs` pin, built and cached |
| CPU budgets | `tests/csky/run.sh` and `run_qpsk.sh`: instructions per sample of each receiver on the CK803S | XuanTie QEMU with the insn plugin. Fails when a mode goes more than 20 % over its measured count (decided), recorded in a checked-in budget file, so CPU regressions show up before the radio drops frames |
| Boot smoke (dm32uv-qemu) | The exact `.bin` we ship boots to Home, answers VERSION on the debug link, and leaves no crash record | dm32uv-qemu with our csky-qemu EPSR patch. PolyForm Noncommercial: fine for private CI, but its binaries and the container never go public |
| Emulator UI and KISS (DM32EMU) | Boot, a scripted key walk with LCD dumps (Packet, Terminal, Monitor, APRS Chat, digi), and `emu/run_dual.sh`: a KISS frame from radio A to B in 1200A, 1200AI, 3600QI and 4800GI | DM32EMU at 5a4f592 with `emu/dm32emu-packet.patch` (MIT). The C4FSK modes and the 24 kHz tap modes aren't modelled (no PHY_RDY, no tap), so they stay on the bench. The screens go up as an artifact to compare by eye; no pixel diffs at first |
| Image variants | The bench, raw and diag builds (`CONFIG_AIR_RAW`, `CONFIG_PKT_DIAG`, the p54bench switches) still compile | Same toolchain image |

**Decided (2026-12-09): all of tier 1 and tier 2 run on the git host's runners, never on the build VM.** The tools
they need (XuanTie QEMU, dm32uv-qemu, DM32EMU, pdn-soundmodem with .NET 10, LinBPQ) go into a CI image of our own,
`dm32-packet-ci`, on ghcr.io as a **private** package (a package's visibility is separate from the repo's; the
workflows read it with their `GITHUB_TOKEN`). A workflow rebuilds it when one of its pins changes. Its Dockerfile in
`ci/` replaces the VM's hand-made set-up, so the recipe is written down. The VM stays for interactive work only.
Why the image stays private:
- dm32uv-qemu is PolyForm Noncommercial: using it is fine, but we don't hand out its binaries.
- pdn-soundmodem and LinBPQ are AGPL/GPL programs, and a public image would make us their distributor.

A public Dockerfile that builds them from source is fine.

### Tier 3: the hardware bench (by hand, before every release)

The bench stays manual: entering BOOTSEL on the node needs a Windows copy, the radios share the laptop's USB, and
everything transmits. What changes is that it becomes one runner with one report.

- **`tools/hil.py run [--suite ...] [--allow-rf]`**, built from the scripts we already have (`pkt_channel_test.py`,
  `l2_bpq_air_test.py`, and the scratchpad's radio-to-radio, OFDM-era and CPU-load scripts, moved into `tools/hil/`).
  It writes a JSON and Markdown report: image version, hat firmware, node build, ports, each check.
- **Rig values in `~/.config/dm32-packet/rig.ini`** (ports, frequency, callsigns, power), never in the repo, as the
  D-STAR bench did.
- **Suites:**

| Suite | Checks |
|---|---|
| flash | stubtool `--rfoundry-enter --write-app` from the previous release to this one; About and VERSION show the release; settings kept, or reset as the release notes say |
| modes vs hat | 9600G, 19200CI, 9600GI, 9600CI, 4800GI: N frames each way through KISS (hat modes 0-4 via the node's `SET MODE`) |
| modes radio to radio | 3600QI, 1200A, 1200AI (the hat can't carry them) and one of the hat modes as a cross-check |
| connected | A SABM/UA session in each mode against LinBPQ (l2_bpq_air_test parts 1-3); the mail client (part 6) in one mode |
| radio UI | Terminal, Monitor, APRS Chat, digipeater, APRS mode and Scan, driven by debug-link keys, with screenshots |
| health | CPU load per mode (the idle counter), TX tail (`aprs.tx_tail_us`), crash record empty, heap and stack low-water marks |

- **On-air limits:** the user sets them once (frequency, power, time caps) and they are written here, as the D-STAR
  bench's 438.800 MHz, lowest power, `--allow-rf` were.
- **Later, if wanted:** a self-hosted runner on the laptop with a `hil` label (RadioFoundry's `hil.yml` pattern) to
  start it from the git host. It would test whatever is on the radio and flash nothing on its own.

## Releases

### Names and what the radio shows

- **Our own numbers, not RadioFoundry's calendar names.** RadioFoundry names releases `vYY.M` (`v26.12`,
  `docs/dev/release.md`). If we used the same scheme, our `v26.12` and theirs would be different firmware with the
  same name. So we use semantic versions: `v0.1.0`, `v0.1.1` for fixes, `v0.2.0` for new features, betas `v0.2.0b1`
  (a short `bN` rather than semver's `-beta.N`, to fit the splash). We stay on `0.x` until the settings layout and
  the KISS/SETHW behaviour are stable, and `v1.0.0` promises they won't break without notice. A number like `0.3.0`
  can't be mistaken for a date.
- **One small patch makes RadioFoundry's tools use it.** `tools/release_version.py` holds the naming rule, and the
  Makefile (`RELEASE=`, and the tag found on HEAD), `release_build.sh` and the site's build all ask it. A patch
  changes its pattern and self-test to ours. The patch is small, and the file rarely changes upstream. Until it
  exists, the Makefile refuses `RELEASE=v0.1.0` ("not a release name").
- **Starting point (agreed 2026-12-09):** betas `v0.1.0b1`, `v0.1.0b2`, then `v0.1.0`. Fixes only, with settings
  untouched: `v0.1.1`. New features, a settings layout change or a re-pin: `v0.2.0`.
- **Names can overlap RadioFoundry's** (user, 2026-12-09: no cap on the major number). Their fix releases look like
  ours: `v26.11.1` is valid in both schemes. So the name alone doesn't say whose firmware a radio runs:
  - our VERSION reply carries `product=packetp` (part of the same small patch as `base=`);
  - the flasher reads a radio's `release=` as a PACKET/P release only when `product=packetp` is there;
  - a radio running RadioFoundry, or anything else, is offered a fresh install rather than an "update".
- **On the radio:** the splash shows `v0.2.0` under the PACKET/P logo. About shows:

      Release  v0.2.0
      Build    3f9c21ab                              (DM32-packet commit; -dirty for an uncommitted tree)
      Base     RadioFoundry 352a320e (2026-12-04)    (or "v26.12+37 (352a320e)", "+3 fixes")

  An untagged build shows only the Build line's commit. The debug link's VERSION gives
  `product=packetp release=v0.2.0 git=3f9c21ab base=352a320e base_fixes=0`. The release files are named
  `packetp-dm32-v0.2.0.bin` and `.json`.
- **The RadioFoundry base is tracked separately from our number** (user, 2026-12-09). Our version says what PACKET/P
  is; the base says which RadioFoundry it is built on. A user or a bug report needs both, and a re-pin should be
  visible without bumping our version scheme.
  - **What "base" means:** the pin plus the backported fixes in `patches/upstream/` (UPSTREAM-STRATEGY). It's
    written as `RadioFoundry <name> +<N> fixes`, where `<name>` is
    `git -C upstream/RadioFoundry describe --tags --always --abbrev=8 <pin>` and `<N>` is how many backports there are.
    - Upstream has no tags yet (checked 2026-12-09), so today that's `RadioFoundry 352a320e`.
    - Once upstream tags releases, the same command gives `v26.12-37-g352a320e`, shown as `v26.12+37 (352a320e)`:
      its release name and how many commits past it.
    - With backports: `RadioFoundry 352a320e +3 fixes`.
  - **Where it shows:**
    - About: a line of its own, "Base: RadioFoundry 352a320e (2026-12-04)", with the pin's commit date.
    - The debug link's VERSION: `base=352a320e` (or the release name) and `base_fixes=3`.
    - The manifest: `radiofoundry: {commit, date, describe, backports: [...]}`.
    - The release notes: "Based on RadioFoundry ...", what changed since the last release's base, and the
      backports by upstream hash.
    - Not on the splash: it has no room for it.
  - **How:** `tools/build-image.sh` works the string out from the pin and `patches/upstream/` and passes it as
    `RFOUNDRY_BASE` / `RFOUNDRY_BASE_FIXES`. A small patch adds them to About and VERSION, as
    RadioFoundry does with `RFOUNDRY_RELEASE`.
  - **Re-pins:** a re-pin needs the full on-air retest (UPSTREAM-STRATEGY) and is a minor bump at least (`v0.3.0`),
    never a patch release. `docs/UPSTREAM.md` keeps the history of each base and the release that first shipped it.
- **Fix the version stamp first** (needed with or without releases). `tools/build-image.sh` passes
  `GITVERSION=<DM32-packet short hash>[-dirty]`, `RFOUNDRY_GIT_TIME=<commit time>` and, on a tag,
  `RELEASE=<tag>` to make. The Makefile's `:=` lines take command-line overrides. `-dirty` should mean DM32-packet's
  tree (`src/`, `patches/`, `build.sh`) is dirty.
- **The RadioFoundry pin goes in the manifest and the release notes**, not on the radio.
- **Rebrand the version strings later**, not here: the APRS-IS login (`vers RadioFoundry ...`) and About's wording
  are SITE-PLAN step 5 territory.

### What a release carries

| File | Why |
|---|---|
| `packetp-<board>-<tag>.bin` | The image, one per radio (`dm32`, `mduv380`; `CONFIG_CODEC_HOST=n`: no AMBE codec, so nothing proprietary to keep out) |
| `packetp-<board>-<tag>.json` (the manifest) | Tag, DM32-packet commit, RadioFoundry base (pin, date, describe, backports), patch count, the CONFIG line, sizes, RAM free, `settings_t` size, SHA-256, the radio's packet modes (`packet_modes`) |
| `SHA256SUMS` | |
| `.elf` and `.map` | To decode a crash record from a user's radio (public: the source is) |
| `RELEASE-NOTES.md` | User-facing changes; **settings kept or reset** (any `settings_t` change); flashing steps; known issues |
| `hil-report.md` | The tier 3 report for this exact image |

### The release steps

1. Main is green: tier 1 on the commit, plus a tier 2 run from the last 24 hours.
2. Tier 3 on the bench with the CI-built image (not a local build), passed or with known issues written down.
3. Settings check: if `settings_t` changed since the last release, the notes say whether settings survive. The
   flash suite proved it on radio 2 (UPSTREAM-STRATEGY: layout changes are always asked first anyway).
4. Licence check: no GPL- or AGPL-derived code in `src/` or `patches/` (the CI grep, and `BORROWED.md` empty);
   every file has an SPDX header (a `reuse lint`-style check in CI).
5. Tag on main. The release workflow rebuilds from the tag, checks the build matches the tested image's SHA-256
   (the build is reproducible: clean tree, commit time), writes the manifest and sums, and makes a draft release.
6. Attach the HIL report, edit the notes, publish. Betas go out as pre-releases.

### In the site's flasher (packetp-site)

Our site has no build service. It installs only the release images it carries (`flasher/release.js`, from
`releases.json` and `firmware/<board>/`), so whatever the flasher offers, the Pages build must download.

- **Default install:** the newest release that isn't a beta. Until `v0.1.0` exists, the newest beta is the default
  (there's nothing else), labelled as a beta.
- **A newer beta** (for example `v0.2.0b1` while `v0.1.1` is current) is opt-in.
  - A notice on the start page and the first install step links to `?version=v0.2.0b1`.
  - The default stays the release, as upstream does.
  - The Pages build downloads both the release's and the beta's assets.
  - `release.js` picks the one `?version=` names.
- **Updates:** the radio's VERSION gives `release=`, so the flasher can say "you have v0.1.0; v0.1.1 is available".
  It offers a beta only through the opt-in link.
- **Naming clash in the site:** our fork already uses `flash.beta.*` / `beta_notice` for the "PACKET/P is a proof of
  concept" warning, which shows on every visit. The pre-release notice needs other names (for example
  `flash.prerelease_offer.*`), or the warning is renamed `flash.poc.*`.
- **Site changes:**
  - Done 2026-12-09 (packetp-site, uncommitted):
    - `cloudflare-build.sh` looks up releases in `PACKET-P/PACKET-P` (`PACKETP_RELEASE_REPO` overrides it) and
      downloads `packetp-*` files.
    - The site's `tools/release_version.py`, the flasher's copy of the rule (`version.js` `releaseKey`) and their
      tests use `vMAJOR.MINOR.PATCH[bN]`.
  - Still to do:
    - ~~The flasher checks `product=packetp` before trusting a radio's `release=`~~: done 2026-12-09 (packetp-site
      d197a32, `isPacketP`): the editor's update offer and the flasher's release matching are for PACKET/P radios only.
    - The Pages build also downloads the newest beta's files, and `release.js` installs the one `?version=` names.
    - The Pages workflow runs on a release and a pre-release being published.
- **Release files:** RadioFoundry's `tools/release.py` names its outputs `rfoundry-<board>-<version>.bin/.json`. Our
  release step names them `packetp-dm32-<version>.bin/.json`, by a rename after `release.py` or a patch to its naming.
  The site takes each image's file name from its manifest, so the manifest's `image.file` must say the new name.

### Going public (once, before the first push)

GitHub serves a release's files only to people who can see the repo, so public releases mean a public repo.
Checked on 2026-12-09:
- No secrets in the tracked files or the history: no keys, no `research/vm` files, no IP addresses.
- No datasheets: `ADF7021.pdf` was never committed.
- The callsigns in tests and docs (2E0SIP, M9RLD) are the owner's own and public anyway.

What's needed:

1. **`LICENSE`** (MIT, as the README says) and **SPDX headers** on our files. `src/pkt` has none today. The patches
   keep RadioFoundry's headers, since they modify MIT code.
2. **Licence rule changes.** BORROWED.md says a private fork may borrow GPL/AGPL code. That stops.
   - An MIT image with GPL code in it would have to go out under the GPL.
   - So: no GPL- or AGPL-derived code in `src/` or `patches/`. CI fails on a `GPL-derived:` / `AGPL-derived:`
     marker.
   - Reading GPL references for facts and ideas stays fine (memory: not clean room), as now.
   - Rewrite BORROWED.md's opening to say this.
3. **`tools/pdn_keyup`** linked pdn-soundmodem (AGPL-3.0-or-later): removed 2026-12-09 (user), with the QPSK
   key-up bench's `pdn` source and `keyframes` command. `tools/qpsk_pdn_keyup.sh` stays, since it only runs pdn's
   decoder program on our WAVs, as the other interop scripts do.
4. **Which branches go up:** main and tags only. `ofdm-experiment`, `adaptive-eq`, `fsk-cpu` and the worktree
   branches stay local unless asked.
5. **Repo settings:**
   - Branch protection on main: tier 1 must pass. You can still push directly if you want.
   - Actions on, with a read-only default token.
   - Issues on, with the issue templates SITE-PLAN step 3 asks for.
   - Private vulnerability reporting.

### Branches

Main is the only long-lived branch. A fix to a release goes on main and gets the next `vYY.M.N`. A `release/vYY.M`
branch is made only if main has moved on to something unsafe to ship. Feature work stays on short branches and
worktrees, as now.

## Order of work

1. **Done (patch 0081, `tools/build-image.sh`):** the version stamp (this repository's commit, `-dirty`, its time),
   `release_version.py` taking `vMAJOR.MINOR.PATCH[bN]`, `RFOUNDRY_BASE` in About ("Base:") and VERSION (`base=`,
   with `product=packetp`); About's firmware line says PACKET/P.
2. **Done:** `tools/build-image.sh` (the CONFIG line and make, here or in the toolchain image) and `tools/ci.sh`
   (steps, not `--quick`). `build.sh` runs it in the development container (`tools/docker-run.sh`). `tools/prepare.sh` fetches RadioFoundry and FreeRTOS at the
   pin when no local clone has it (`tools/pin.sh`), so the build needs nothing outside the repository.
3. **Done except pushing:** LICENSE, SPDX headers (REUSE.toml for data), the licence rule (BORROWED.md, a CI check),
   `.github/workflows/ci.yml`. Checked in a clean ubuntu:24.04 container on the VM: checks, prepare (from GitHub),
   refs, packet tests and the RadioFoundry host tests pass.
4. **Done:** RadioFoundry submodule (UPSTREAM-STRATEGY decision 1): CI, `prepare.sh` and the release read the pin
   from it.
   **Done (2026-12-09): no build VM in the repository.** `tools/vm.sh` is gone; `tools/docker-run.sh` runs any command
   in a development container (`ci/Dockerfile`: the toolchain image plus the test dependencies) with a copy of the
   tree, on the local docker or on `DOCKER_HOST` (`ssh://host`, from the environment or the git-ignored hook `tools/get-docker-host`).
   `test.sh`, `build.sh` and `test-image.sh` are built on it; `build.sh` keeps the image on the docker host (the `packetp-out` volume) for `test-image.sh` to test and `get-image.sh` to download, `tools/get-github-image.sh` fetches a CI or release image, `flash.sh` flashes; docs/BUILDING.md walks through the round. A build machine's address and key live in the user's ssh configuration, written by
   whatever creates the machine, outside this repository. The test scripts default to `build/ci-tools` (QEMU, DM32EMU,
   LinBPQ from `ci/build-tools.sh`) and `build/rf`; the pdn-soundmodem scripts take `PDN=`; `l2_bpq_air_test.py`
   takes `BPQ_HOST` (an ssh host name) for LinBPQ.
   **Still parked (user, 2026-12-09):** the on-air bench scripts' use of the hat's control library in
   `../PACKET-HS-7021/tools` (`tools/l2_bpq_air_test.py`, `tools/pkt_channel_test.py`).
5. `tools/hil.py` from the existing scripts; move the scratchpad scripts in.
6. **Release workflow done** (`.github/workflows/release.yml`, `tools/package-release.py`: a tag's tests, image,
   packetp-dm32 files and a draft release; publishing pings the site with `SITE_DISPATCH_TOKEN`). Packaging checked on
   the VM for `v0.1.0b1`. The first beta itself is still to tag.
7. **Tier 2 done, without an image** (2026-12-09): `ci/build-tools.sh` builds XuanTie QEMU (with csky-rust-buildroot's
   published patches, plain ck803), DM32EMU (with `emu/dm32emu-packet.patch`) and LinBPQ from source at pinned
   commits, and `.github/workflows/extended.yml` keeps them in the Actions cache: no private image, nothing of theirs
   published. `tools/extended.sh` runs LinBPQ interop, the CPU budget (`tests/csky/budget.txt`, +20 %) and DM32EMU's
   two-radio test in 1200A, 1200AI and 3600QI (4800GI moved to the receive tap, which the emulator doesn't model).
   Checked in a ubuntu:24.04 container on the VM: interop 15/15 and 17/17, the CPU counts equal to the VM's to the
   instruction, the three modes received. Started by hand for now (user, 2026-12-09: the schedule is to be decided).
   Not yet: pdn-soundmodem interop (.NET), dm32uv-qemu's boot smoke test (PolyForm Noncommercial: left out), the
   image variants' builds.
8. The site's flasher reads our releases (SITE-PLAN step 2).

## Decisions to make

1. **Bench on-air limits** for unattended tier 3 runs: frequency, power (500 mW is fine per 2026-12-08), time caps.

Decided 2026-12-09: tiers 1 and 2 run on the git host's runners (our CI image, not the VM); gates are 6 KB RAM free
and each mode's measured CPU plus 20 %; our own semantic versions `v0.x.y` (RadioFoundry's `vYY.M` would be
confusing), with the RadioFoundry base tracked beside it, not in it; hosted on GitHub as the public repo
`PACKET-P/PACKET-P`, with public releases named `packetp-dm32-<version>.bin/.json`; `tools/pdn_keyup` removed.
