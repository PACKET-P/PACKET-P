<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# PACKET/P on the Baofeng DM-1701 (Retevis RT84)

Status 2026-12-24: it builds and passes the host tests. **Nothing has run on a DM-1701**: we don't have one.

## Scope

1200A and 1200AI only (user, 2026-12-24), because the other modes can't be checked without a radio.
`CONFIG_PKT_NON_AFSK=n` (patch 0170, `src/pkt/pkt_mode.c`) leaves the other six out: the menus skip them, KISS SETHW
refuses them, and a saved one reads as 1200A. APRS, connected packet, KISS and Frames are built as on the RT3S.

## Why it is a small port

The DM-1701 is RadioFoundry's `dm1701` board, "supported" there and run on real radios by them. It shares
`boards/uv380_family` with the RT3S (`mduv380`), so PACKET/P's STM32 patches (0102, 0124-0135, 0168, 0169) already
apply to it.

| | DM-1701 against the RT3S |
|---|---|
| MCU, memory, HR_C6000, AT1846S, PA and audio wiring, USB | the same (RadioFoundry docs/spec/hardware-dm1701.md 17) |
| 1200A / 1200AI transmit and receive | the same code: the AT1846S tone generator, and FM audio on I2S |
| Power calibration factors, power levels, DMR PA ramp | its own values (`boards/dm1701/board.c`) |
| Receive spur table | none. RadioFoundry's notes list no spur at 136.5, 409.5, 448 and 455 MHz; no full survey is recorded |
| Screen | 160 x 120 visible (the RT3S 160 x 128), 5 px inset left and right |
| Keys | its own matrix, three side keys, P1 and P2 |
| Bootloader | the same kind (USB DFU), another key; entered with PTT + SK1 |

## Done

- `BOARD=dm1701` in the build, download and packaging scripts and in CI's image matrix.
- Patch 0170: the switch, and the packet screens' checks on the 160 x 120 panel with an AFSK-only build.
- `tests/test_mode_afsk.c`: the mode table and every SETHW byte in an AFSK-only build.
- Image: 516,592 bytes, 70 % of the flash region; RAM 91 % (11 KB free), CCM 99.6 % (the task heap fills it), as the RT3S.

## Open

1. **A tester with a radio.** Nothing below replaces it. In order: boots, screen the right way up and colored, keys,
   battery and volume; receive 1200A on an FM and on a PACKET channel (patch 0169's path); transmit into a dummy load,
   deviation looked at; 1200A then 1200AI both ways; KISS over USB; settings kept over a restart.
2. **First install.** From stock through the DFU bootloader. RadioFoundry marks its running-radio flash stub untested on
   this board (`board.toml` `[flash.stub] tested = false`), so updates from PACKET/P by the stub are unproven too.
3. **Release.** Not in `.github/workflows/release.yml` yet, on purpose. The web site needs the board, its screen and an
   "untested" label.
4. **Task stacks, the RT3S's too.** RadioFoundry's static check (`make stack-check`, not in our CI) gives the same three
   tasks over on both radios. Its worst case for `ui` is 2712 bytes in a 2464-byte stack, so past the end, not only into
   the margin. `start` and `dmr` fit but are 40 and 168 bytes into the check's reserve (208 bytes port overhead, 128
   margin). It is a static worst case: no overflow has been seen on the RT3S. CCM, where the stacks live, is full, so
   the room has to be found.
5. The RT84 is the same board to RadioFoundry, with several details marked unverified (its screen may show 128 rows).
