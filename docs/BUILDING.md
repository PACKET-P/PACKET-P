<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Building, testing and flashing

This page covers the round from a change to a radio running it. Each step is one script at the top of the tree:

| Step | Command | Runs |
| --- | --- | --- |
| 1. Test | `./test.sh` | in a container |
| 2. Build the image | `./build.sh` | in a container |
| 3. Test the image | `./test-image.sh` | in a container |
| 4. Get an image (optional) | `./get-image.sh [COMMIT \| BRANCH \| TAG \| latest]` | on your machine (from GitHub) |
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

By default `tools/docker-run.sh` uses your local docker. To use another machine, such as a bigger box or a cloud VM:

1. Give the machine a `Host` entry in `~/.ssh/config` with its address, user and key, for example
   `Host build-box`. The user there must be able to run docker.
2. Copy the hook and edit it to print `ssh://build-box`:

   ```
   cp tools/get-docker-host.example tools/get-docker-host
   chmod +x tools/get-docker-host
   ```

   Git ignores `tools/get-docker-host`, so your machine's details stay out of the repository. The hook runs before
   every container run and can do more than print a name: start the machine, look up its address, or refuse with a
   message when it isn't running.
3. Check it: `tools/docker-run.sh 'uname -a'` should print the build machine's kernel.

A `DOCKER_HOST` set in your environment takes priority over the hook, and `DOCKER_HOST=` with an empty value means
the local docker. Your docker client must be recent enough for the daemon: docker 29 refuses clients older than
API 1.44 (docker 24 is too old).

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

Like `./test.sh`, it is a shortcut for a `tools/docker-run.sh` command:

```
tools/docker-run.sh -o build/rfoundry_dm32_packet.bin -o build/rfoundry_dm32_packet.elf \
    -o build/rfoundry_dm32_packet.map 'tools/prepare.sh && tools/build-image.sh'
```

It prepares the tree and builds the DM-32UV image in a container, then copies the image back to `build/`:
- `rfoundry_dm32_packet.bin`, the image to flash;
- `rfoundry_dm32_packet.elf`, with symbols, for crash records and the debug link;
- `rfoundry_dm32_packet.map`, the size breakdown.

The image is stamped with this repository's commit, with `-dirty` when you have uncommitted changes. About and the
debug link's VERSION show that stamp, so you can always tell what a radio is running.

You can add make variables. For example, `./build.sh CONFIG_PKT_C4_TAP=n` turns off one of the switches listed in
`tools/build-image.sh`, and `./build.sh RELEASE=v0.1.0b1` stamps a release name (the release workflow does this
for tags).

## 3. Test the image

These are the extended tests, `tools/extended.sh` (CI runs them by hand, from the Extended tests workflow):

```
./test-image.sh
```

- **interop:** the AX.25 link and the mail client against LinBPQ's node and BBS;
- **cpu:** the receivers' instructions per sample on the CK803 in QEMU, against `tests/csky/budget.txt`. A mode fails
  if it is 20 % over its budget;
- **emu:** two emulated DM-32UVs in DM32EMU running the image, sending KISS frames from one to the other in 1200A,
  1200AI and 3600QI.

The first run builds QEMU, DM32EMU and LinBPQ from source, which takes about 15 minutes. Docker volumes keep them for
later runs. Logs and the CPU counts are copied back to `build/extended/`.

You can name the steps, for example `./test-image.sh emu`. It is a shortcut for
`tools/docker-run.sh -o build/extended 'tools/ci.sh prepare && tools/extended.sh tools [STEP...]'`.

The other modes (4800GI, the 9600 and 19200 modes) and anything over the air need real radios. See
[TURNAROUND.md](TURNAROUND.md) and the bench scripts in `tools/`.

## 4. Get an image (optional)

Skip this step if you built the image yourself: `./build.sh` has already put it in
`build/rfoundry_dm32_packet.bin`. Use it to fetch an image GitHub built instead, such as CI's build of a commit you
pushed or a release:

```
./get-image.sh                # CI's image of your current commit (once you've pushed and its CI run has finished)
./get-image.sh 1a2b3c4d       # CI's image of that commit
./get-image.sh main           # CI's image from the branch's newest successful run
./get-image.sh v0.1.0b1       # that release
./get-image.sh latest         # the newest release, betas included
```

The files go to `build/download/<commit or tag>/`. The script ends by printing the `./flash.sh` command for the
image.

- **CI images:** every push builds the image (with its `.elf`, `.map` and build log) as an artifact named
  `packetp-dm32-<commit>`. GitHub serves artifacts only to a signed-in user, so this needs the GitHub CLI, logged in
  with `gh auth login`. You can also download them from the run's page in Actions.
- **Releases:** each one ships these files:
  - `packetp-dm32-<tag>.bin` and its `.json` manifest;
  - `.elf` and `.map`;
  - `LICENSE` and `SHA256SUMS`.

  Downloading a release needs only curl, and `get-image.sh` checks the files against `SHA256SUMS`. The web flasher at
  <https://packet-p.github.io/> also installs releases straight from the browser.

`PACKETP_REPO=owner/name ./get-image.sh ...` fetches from a fork.

For anything else a container made, `tools/docker-run.sh -o PATH ...` copies PATH (a file or a directory in the tree)
back after its command finishes.

## 5. Flash

This works on a radio already running PACKET/P or RadioFoundry, connected by its USB cable:

```
./flash.sh /dev/ttyACM0                          # build/rfoundry_dm32_packet.bin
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

`tools/docker-run.sh [-o PATH]... [-e VAR]... 'COMMAND'` runs each command in a new container from `ci/Dockerfile`.
The image is rebuilt when that file or `ci/build-tools.sh` changes.

The tree is copied in, not mounted, so a remote daemon works the same as a local one. The copy is everything git
knows of: tracked files, untracked files it doesn't ignore, and `.git` (for the version stamp and the checks). It
leaves out `build/` and `ref/`.

Three named volumes keep the slow downloads between runs:
- `packetp-upstream`: the RadioFoundry clone;
- `packetp-ref`: the reference projects the tests read;
- `packetp-ci-tools`: QEMU, DM32EMU and LinBPQ.

`docker volume rm packetp-upstream packetp-ref packetp-ci-tools` starts afresh. Each run has its own container, so
several can share a build machine at once.
