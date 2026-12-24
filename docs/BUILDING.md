<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Building, testing and flashing

This page covers the round from a change to a radio running it. Each step is one script at the top of the tree:

| Step | Command | Runs |
| --- | --- | --- |
| 1. Test | `./test.sh` | in a container |
| 2. Build the image | `./build.sh` | in a container |
| 3. Test the image | `./test-image.sh` | in a container |
| 4. Download the image (optional) | `./get-image.sh` | from the docker host to your machine |
| 5. Flash it | `./flash.sh PORT` | on your machine (it needs the serial port) |

The container steps all go through `tools/docker-run.sh`, which you can also use for any other command.

Everything runs in a docker container, either on your machine or on a build machine you reach over ssh. You need
only git, docker and, for flashing, Python 3 with pyserial. [DEVELOPING.md](DEVELOPING.md) covers the repository
layout and the patch workflow.

## Setting up

```
git clone https://github.com/PACKET-P/PACKET-P.git
cd PACKET-P
```

No `--recursive` is needed. The first run fetches RadioFoundry at the pinned commit (`upstream/RadioFoundry`).

### Where the containers run

`tools/docker-run.sh`, and every step that uses it, picks the docker host in this order:
1. `DOCKER_HOST` in your environment, if it is set. Set but empty (`DOCKER_HOST=`) means the local docker.
2. Otherwise, what `tools/get-docker-host` prints, if that file exists. Empty output means the local docker. If the
   file isn't executable, the run stops and says so.
3. Otherwise, the local docker.

With no hook and no `DOCKER_HOST` you need no set-up at all: everything runs on your machine's docker. When a run
uses another machine, it starts by printing `docker-run: docker on ...`.

To use another machine, such as a bigger box or a cloud VM:

1. Give the machine a `Host` entry in `~/.ssh/config` with its address, user and key, for example
   `Host build-box`. The user there must be able to run docker.
2. Copy the hook and edit it to print `ssh://build-box`:

   ```
   cp tools/get-docker-host.example tools/get-docker-host
   chmod +x tools/get-docker-host
   ```

   Git ignores `tools/get-docker-host`, so your machine's details stay out of the repository. The hook runs before
   every container run and can do more than print a name: start the machine, look up its address, or exit non-zero
   with a message to stop the run when the machine isn't up.
3. Check it: `tools/docker-run.sh 'uname -a'` should print the build machine's kernel.

To go back to the local docker, delete `tools/get-docker-host`, or run a single step locally with
`DOCKER_HOST= ./build.sh`.

Your docker client must be recent enough for the daemon: docker 29 refuses clients older than API 1.44 (docker 24 is
too old).

## 1. Test

```
./test.sh
```

This runs `tools/ci.sh`, what CI runs on every push:
- **checks:** no datasheets, no GPL-derived code, SPDX headers, patch numbers;
- **prepare:** RadioFoundry at the pin with `patches/` applied, into `build/rf`;
- the **packet host tests** (`tests/`);
- **RadioFoundry's host tests** that the patches touch;
- a warning-free **image build**.

It takes a few minutes. The first run takes longer: it builds the container image (`ci/Dockerfile`, RadioFoundry's
C-SKY toolchain image plus the test dependencies) and fetches RadioFoundry.

To run only some steps, name them:

```
./test.sh checks prepare packet-tests
```

`tools/ci.sh` lists its steps at its top. `./test.sh` is a shortcut for
`tools/docker-run.sh 'tools/ci.sh [STEP...]'`.

## 2. Build the image

```
./build.sh
```

This prepares the tree and builds the DM-32UV image in a container. The image stays on the docker host, in the
`packetp-out` volume, so step 3 can test it and step 4 can download it. Each build replaces the last one there.

The image is stamped with this repository's commit, with `-dirty` when you have uncommitted changes. About and the
debug link's VERSION show that stamp, so you can always tell what a radio is running.

You can add make variables. For example, `./build.sh CONFIG_PKT_C4_TAP=n` turns off one of the switches listed in
`tools/build-image.sh`, and `./build.sh RELEASE=v0.1.0b1` stamps a release name (the release workflow does this
for tags).

`./build.sh BOARD=mduv380` builds for the Retevis RT3S / TYT MD-UV380 instead (work in progress, branch `rt3s`:
[RT3S-PORT-PLAN.md](RT3S-PORT-PLAN.md)). Download it with `./get-image.sh mduv380`. It goes to
`build/rfoundry_mduv380_packet.*`. `BOARD=dm36` does the same for the Baofeng DM-36 (`./get-image.sh dm36`,
`BOARD=dm36 ./flash.sh PORT`), and `BOARD=dm1701` for the Baofeng DM-1701 (AFSK 1200 only, never run on a
radio: [DM1701-PORT-PLAN.md](DM1701-PORT-PLAN.md)). The emulator tests (`./test-image.sh`) are for the DM-32 only, and `./flash.sh` for the
DM-32 and the DM-36.

## 3. Test the image

These are the extended tests, `tools/extended.sh` (CI runs them by hand, from the Extended tests workflow):

```
./test-image.sh
```

- **interop:** the AX.25 link and the mail client against LinBPQ's node and BBS;
- **cpu:** the receivers' instructions per sample on the CK803 in QEMU, against `tests/csky/budget.txt`. A mode fails
  if it is 20 % over its budget;
- **emu:** two emulated DM-32UVs in DM32EMU running the image from step 2, sending KISS frames from one to the other
  in 1200A, 1200AI and 3600QI. The run prints the version of the image it's testing. If you haven't built one, it
  builds one for the test.

The first run builds QEMU, DM32EMU and LinBPQ from source, which takes about 15 minutes. Docker volumes keep them for
later runs. Logs and the CPU counts are copied back to `build/extended/`.

You can name the steps, for example `./test-image.sh emu`.

The other modes (4800GI, the 9600 and 19200 modes) and anything over the air need real radios. See
[TURNAROUND.md](TURNAROUND.md) and the bench scripts in `tools/`.

## 4. Download the image (optional)

```
./get-image.sh
```

This copies the image from step 2 off the docker host into `build/` on your machine:
- `rfoundry_dm32_packet.bin`, the image to flash;
- `rfoundry_dm32_packet.elf`, with symbols, for crash records and the debug link;
- `rfoundry_dm32_packet.map`, the size breakdown;
- `build.txt`, the build log.

It prints the image's version. You need it only to flash or inspect the image on your machine; steps 1 to 3 don't.

### An image GitHub built

`tools/get-github-image.sh` fetches CI's build of a commit you pushed, or a release, into
`build/download/<commit or tag>/`:

```
tools/get-github-image.sh                # CI's image of your current commit (once its CI run has finished)
tools/get-github-image.sh 1a2b3c4d       # CI's image of that commit
tools/get-github-image.sh main           # CI's image from the branch's newest successful run
tools/get-github-image.sh pr/12          # CI's image of pull request 12
tools/get-github-image.sh v0.1.0b1       # that release
tools/get-github-image.sh latest         # the newest release, betas included
```

- **CI images** need the GitHub CLI, logged in with `gh auth login`, because GitHub serves build artifacts only to a
  signed-in user. Every push builds one per radio, named `packetp-dm32-<commit>` (and `packetp-dm36-<commit>`
  for the DM-36, `packetp-mduv380-<commit>` for the RT3S). `BOARD=dm36` or `BOARD=mduv380` in front fetches that
  radio's image, for releases too.
- **Releases** need only curl. The files are checked against the release's `SHA256SUMS`. The web flasher at
  <https://packet-p.github.io/> also installs releases straight from the browser.

It ends by printing the `./flash.sh` command for the image. `PACKETP_REPO=owner/name` fetches from a fork.

### An image of a branch or pull request

There are two ways to get one:
- **Build it yourself:** `git switch BRANCH` (or `gh pr checkout 12`), then `./build.sh` and `./get-image.sh`. The
  image carries that commit's stamp.
- **Take CI's:** every push to a pull request builds an image, so `tools/get-github-image.sh pr/12` (or the branch's
  name) downloads the newest one. CI builds the pull request merged into main, so the image's version is that merge
  commit, and its build source says `pr`. A branch without a pull request gets no CI image.

Then flash it with `./flash.sh PORT build/download/<commit>/rfoundry_dm32_packet.bin`, or in the web flasher: under
"build it yourself", the "Firmware file (.bin)" picker installs your own file. The website can't build a branch
itself, as it has no build service.

## 5. Flash

This works on a radio already running PACKET/P or RadioFoundry, connected by its USB cable:

```
./flash.sh /dev/ttyACM0                          # build/rfoundry_dm32_packet.bin, from ./get-image.sh
./flash.sh /dev/ttyACM0 packetp-dm32-v0.1.0b1.bin
```

It runs on your machine, not in a container, because it needs the serial port. It uses RadioFoundry's
`stub/stubtool.py` from `build/rf`; when `build/rf` is missing it makes it with `tools/prepare.sh`, which compiles
nothing. Only the changed flash sectors are written, then the radio restarts into the new image. Settings and the
codeplug stay.

The port is `/dev/ttyACM0` on Linux, `/dev/cu.usbmodem*` on macOS and `COMx` on Windows. To be sure an image is
safe, check it first in the emulator (step 3) or on a spare radio.

**Recovery, if an image doesn't start:**
1. Hold PTT and SK1 while powering on. The green LED shows update mode. If the firmware keeps the power latched,
   pull the battery first.
2. From `build/rf`, run:

   ```
   tools/serial_loader.py --model dm32 IMAGE --port PORT --yes
   ```

**A radio on the stock firmware:** install the first time with the web flasher, or follow RadioFoundry's
`docs/user/02-installing.md` (in `build/rf`).

## Without docker

With `csky-elf-gcc` on `PATH` and the packages `ci/build-tools.sh --apt` lists (Ubuntu 24.04 names), the same
scripts run directly:

```
tools/ci.sh
tools/prepare.sh && tools/build-image.sh
tools/extended.sh
```

## How the container works

`tools/docker-run.sh [-n] [-o PATH]... [-e VAR]... 'COMMAND'` runs each command in a new container from
`ci/Dockerfile`. The image is rebuilt when that file or `ci/build-tools.sh` changes. `-o PATH` copies a file or
directory back afterwards, `-e VAR` passes an environment variable in, and `-n` skips copying the tree in.

The tree is copied in, not mounted, so a remote daemon works the same as a local one. The copy is everything git
knows of: tracked files, untracked files it doesn't ignore, and `.git` (for the version stamp and the checks). It
leaves out `build/` and `ref/`.

Four named volumes on the docker host outlive the containers:
- `packetp-upstream`: the RadioFoundry clone;
- `packetp-ref`: the reference projects the tests read;
- `packetp-ci-tools`: QEMU, DM32EMU and LinBPQ;
- `packetp-out`, mounted at `/out`: the last image `./build.sh` made.

`docker volume rm packetp-upstream packetp-ref packetp-ci-tools packetp-out` starts afresh. Each run has its own
container, so several can share a build machine at once. They share `/out`, though, so the last build wins.
