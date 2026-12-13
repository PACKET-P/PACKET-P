<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Contributing to PACKET/P

Issues and pull requests are welcome, and so are forks. This page covers the rules a change has to meet. For detail,
see [docs/DEVELOPING.md](docs/DEVELOPING.md) (the repository layout and the patch workflow) and
[docs/BUILDING.md](docs/BUILDING.md) (test, build, flash).

PACKET/P is built on [RadioFoundry](https://github.com/radiofoundry/radiofoundry) but is a separate project. A bug
in RadioFoundry's own behaviour, one that isn't caused by our patches, belongs upstream.

## Patches on a pinned RadioFoundry

RadioFoundry is pinned at one commit, the `upstream/RadioFoundry` submodule. Nobody edits or commits inside it. All
our changes live in two places:

- `src/pkt/`: the mode-neutral packet code (IL2P, the receivers, AX.25, mail), copied into the build as `core/pkt`.
- `patches/NNNN-name.patch`: every change to RadioFoundry's own files, applied in order on the pin.

The round:

1. `tools/prepare.sh` makes `build/rf`: the pin as a git repository, one commit for each patch, and `src/pkt` copied
   in.
2. Edit in `build/rf`, or in `src/pkt`.
3. `tools/mkpatch.sh NAME` saves your edits in `build/rf` as the next numbered patch. **Do this before building:**
   `./build.sh` runs `prepare.sh`, which throws away uncommitted edits in `build/rf`.

Rules for the series:

- One patch for each logical change, named for what it does (`0119`'s tick rate, `0121`'s terminal fix).
- Don't rewrite a patch that is already on `main`: change it with a new patch. Patch numbers must be unique, and
  gaps are fine (CI checks this).
- Don't move the pin in a feature pull request. Upstream fixes come in as backports, and a re-pin is a separate step
  the maintainer decides on ([docs/UPSTREAM-STRATEGY.md](docs/UPSTREAM-STRATEGY.md)).

## Testing

Every pull request:

- **`./test.sh` passes.** It runs `tools/ci.sh`, which is what CI runs on every pull request:
  - the repository checks (no PDFs, no GPL-derived markers, SPDX headers, patch numbers);
  - the pin with the patches applied;
  - the packet host tests;
  - RadioFoundry's host tests that the patches touch;
  - a warning-free image.
- **Comes with tests.** New behaviour gets a host test in `tests/`, and a bug fix gets the test that would have
  caught it. If part of a change can't be reached from the host tests (a register write, timing on the radio), say
  so in the pull request and test the logic around it.

Depending on what you change:

- **Modems and receivers:** run the extended tests (`tools/extended.sh`, or the Extended workflow): LinBPQ
  interop, the CPU budget on the CK803 in QEMU, and two emulated radios. If you change the CPU cost on purpose,
  update `tests/csky/budget.txt` (`python3 tests/csky/budget.py --update build/extended/cpu.txt`) and say why.
- **Screens:** regenerate the affected `docs/screens/` images with the UI simulator and commit them.
- **Image size and memory:** keep at least 6 KB of RAM free and the image within its app region. The build's check
  that every section is in the `.bin` must pass. Each of these has bricked a radio before, so don't loosen them to
  make a change fit.
- **Before a radio you rely on:** try a new image with `./test-image.sh` or on a spare radio. If an image doesn't
  start, the recovery steps are in [BUILDING.md](docs/BUILDING.md#5-flash).

## Changes to the RF output

**A change that affects what the radio transmits isn't merged until it has been tested on air.** That covers:

- the modulators: the software modulator, its tick rate, pulse shaping, the bias DAC and deviation;
- keying: TXDELAY, key-up and unkey timing, the transmit-to-receive turnaround;
- power levels, filters, bandwidth and gain settings;
- a new mode, or a change to an existing mode's parameters.

Test it like this:

- **Spectrum:** transmit into a dummy load and measure it before and after the change with an RTL-SDR
  (`tools/txspectrum/`): the occupied bandwidth, and the spurs and harmonics.
- **Eye diagrams:** for a modulation change, measure each affected mode ([docs/EYE-DIAGRAMS.md](docs/EYE-DIAGRAMS.md),
  `tools/eye_plots.py`).
- **Decode:** check that another station decodes it (a second radio, a NinoTNC or an MMDVM_HS hat), in each affected
  mode.
- **The pull request:** attach the plots or numbers and list what you tested with.

If you can't test on air, open the pull request anyway and say so. Someone with the bench can test it, and it waits
until they have. Transmitting is your licence and your responsibility: use a dummy load, a frequency you may use and a
low duty cycle.

## Licence and borrowed code

PACKET/P is MIT licensed. You keep the copyright in what you write. By contributing, you license it under the
project's MIT licence, credited to "The PACKET/P Authors" (your name is in the git history).

- Every source file and script starts with an SPDX header in the style of its neighbours. Data files that can't hold
  a comment get an entry in `REUSE.toml`.
- **This project isn't clean-room, but it holds no GPL code.** You may read GPL and AGPL projects (pdn-soundmodem,
  MMDVM-TNC, QtSoundModem, LinBPQ, Dire Wolf) for facts, numbers and ideas, but don't copy or translate their code.
  CI rejects `GPL-derived:` and `AGPL-derived:` markers.
- Anything taken from a reference, whether code from a permissive project or an idea or fact from a GPL one, gets a
  note in [docs/BORROWED.md](docs/BORROWED.md).
- Never commit datasheets, stock firmware, codec code or memory dumps.

## AI-assisted contributions

These are welcome, and you don't need to say you used AI. The same rules apply as to any other change: you
understand it and can explain it, it passes the tests, RF changes are measured on real hardware, and you don't ask a
model to reproduce GPL code.

## Code

- C11 (gnu11), zero warnings in the image build. Follow the style of the file you are editing.
- Comments say why, not what. When a value comes from a measurement, say so, with what was measured and when, as
  the existing code does.
- Keep `src/pkt` host-testable: no RTOS calls or blocking waits in the protocol and modem code.
- Flash, RAM and task stacks are tight. Anything sizeable goes behind a `CONFIG_` switch. Keep large buffers off the
  task stacks (one overflowed the UI task's), and check the RAM free figure the build reports.
- New user-facing strings go into the translation catalogues as well as the English source.
- One way to do a thing. Extend an existing service rather than adding a second transport, store or parser for the
  same job. Before you add a new mode, transport or file format, open an issue so we can agree on the design.
- RadioFoundry's `docs/dev/contributing.md` and `docs/spec/gotchas.md` (in `build/rf`) describe the code we patch.
  Read the part about the subsystem you are changing.

## Branches, commits and pull requests

- Work on a branch with any name and open a pull request into `main`. Pull requests are merged with a merge commit.
- A commit subject describes the new behaviour in the present tense, with the patch number when it adds one:
  `Software modulator tick at 125 kHz (patch 0119)`.
- One topic per pull request: split unrelated changes into separate ones.
- Update the docs your change affects: the README's mode table, `docs/PLAN.md` and `docs/TODO.md`.
