<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# RadioFoundry changes reviewed

The triage log of [UPSTREAM-STRATEGY.md](UPSTREAM-STRATEGY.md).

- Pin: `2bb59fe1` (2026-12-18).
- Last commit reviewed: `d7e27d9a` (2026-12-23).

## Taken (`patches/upstream/`)

Delete each one when the pin moves past it.

| Commit | Fix | Radios | Changes from upstream's version |
|---|---|---|---|
| `9c705d7e` (#1880) | Reception through the FM copy keeps its timing after a transmission | RT3S | A variable in the test renamed: our pin already has a `c` there |
| `9f958c4c` (#2166) | A settings change isn't lost when the radio task's queue is full | All | Its test isn't in upstream's `run-core` list, which our 0033 changes; `tools/ci.sh` runs it |
| `82d657e1` (#2171), its flash part | Block protection found on the data flash is cleared at start-up, for this power-up only | All | The commit's other fixes left out. The known chip families are listed in `spi_nor.c`: upstream's `flash_parts.h` is later than the pin. A chip of another family is used as before, its protection left alone (as upstream since `99a4c0ca`) |
| `930c71dc` (#1505) | A position weeks out of date isn't taken for a new one | All | None |

## Pass `2bb59fe1..d7e27d9a` (2026-12-23, 106 commits)

All titles were read, and the message and files of those that looked relevant.

| Commit | Title | Verdict | Reason |
|---|---|---|---|
| `f91270d7` | Radio: end the FM monitor latch when the channel changes (#2092) | ask | A fix in our image. One conflict |
| `d31a1335` | Scan: MD-9600 tone probe, DCS start lock (#2113) | ask | Its DCS part is in our image |
| `a3db0ac3` | Debug link: setting the VFO frequency is simplex unless a TX frequency is given (#2048) | ask | Affects bench tests |
| `76e23483` | UI: signal meter keeps its length (#1477) | ask | Cosmetic |
| `3df5b516` | Radio: receive and message fixes (#2146) | defer | P25, NXDN, YSF, DMR texts and the digital monitor |
| `1e21146b` | Radio: batched fixes for trunking, scan and SCT (#2191) | defer | Mostly modes and radios we don't build, and many conflicts |
| `99a4c0ca` | Flash: accept data flash parts not in the table (#2189) | skip | Fixes `20ddd56f`, which is later than the pin |
| `e5061f5e` | Bluetooth: shared stack, AT+ modules, BT01 (#2026) | defer | Feature. At a re-pin it meets our own DM-36 driver |
| The rest | | skip or defer | Features, dual watch, trunking, other radios, the site, tests, tools and docs |

The site's fixes (`site/`) belong to the packet-p.github.io repository, which has its own fork point.
