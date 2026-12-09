<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# GFSK 4800 on the DM-32: why the FM audio path fails (measured 2026-12-06)

Bench: the DM-32 (DM32-packet, diagnostics build with `CONFIG_AIR_RAW=y` and patch 0013's receive tap) and an
MMDVM_HS hat (PACKET-HS-7021 firmware) on 438.800 MHz, a few metres apart. Captures are in `build/captures/` (not
committed): 8 kHz, int8 (int16 >> 8) unless noted.

## Receive: the two copies of the discriminator

The hat transmitted its deviation test pattern (`CTEST`, GFSK: 00001111 at 4800 Bd, a 600 Hz square at ±1.2 kHz),
then GFSK frames. The radio captured the same signal two ways:

- **FM-mode copy:** what DM32-packet's GFSK demodulator gets now. FM channel, band-pass off (`rx_flat`); patch
  0013's tap on `aprs_rx_audio`.
- **DMR-set-up copy:** the copy C4FSK uses (`modem-hrc7000.md` 10.1). The air interface's baseband tap
  (`CONFIG_AIR_RAW`), APRS receive off.

The test square's harmonics, against what the square plus the hat's own Gaussian BT 0.5 shaping should give
(3rd: −11.2 dB, 5th: −18.7 dB):

| Copy | 3rd harmonic (1.8 kHz) | 5th harmonic (3 kHz) |
|---|---|---|
| FM mode | −23.6 dB (−12.4 dB extra) | −36.0 dB (−17.3 dB extra) |
| DMR set-up | −12.8 dB (−1.6 dB extra) | −23.5 dB (−4.8 dB extra) |

In the FM-mode copy the alternating preamble (a 2400 Hz tone) is 12 dB under where it should be next to the
600 Hz square, and the frame data carries 80–88 % of its energy under 1 kHz. Above 3 kHz the copy is gone
(−64 dB at 3.4 kHz). That is FM de-emphasis (−6 dB per octave) plus an audio low-pass. FM_BANDWIDTH b6 (band-pass)
off does not remove it. The DMR-set-up copy is close to flat up to its 3 kHz edge.

Decoded offline with DM32-packet's own `pkt_gfsk_rx` (`tests/decode_s8.c`):

| Capture | Frames |
|---|---|
| FM-mode copy, 3 frames sent | 0 (no sync), also with a first-order de-emphasis undone (a = 0.5 to 0.95) |
| DMR-set-up copy, 3 frames sent | **3 of 3**, no equalizing |

## Transmit

- **Through the FM path** (the prompt FIFO, FM_BANDWIDTH b6 and b4 off), the hat's raw demodulator bits
  (`CCAP`) show:
  - no alternating preamble (longest alternating run 9 bits, against about 1400 sent);
  - long runs (23 and 94 bits);
  - one inverted sync with 1 bit wrong, then an uncorrectable IL2P header.
  On air: 0 of 10 frames.
- **Through the HR_C7000's 4FSK PHY** as a 2-level stream (outer symbols, 1 = +3; `tests/gfsk_syms.c`, the debug
  link's `air tx`): **3 of 3** decoded by the hat at an outer deviation of 1200 Hz, and 0 of 3 at 1944 Hz (too wide
  for the hat's GMSK set-up).

## Conclusion

The HR_C7000's FM audio paths, receive copy and prompt-FIFO modulation alike, are voice paths: de-emphasized or
pre-emphasized and band-limited to about 3 kHz. 1200-baud AFSK and QPSK 3600 (a 1650 Hz carrier) live inside that.
4800-baud GFSK, which needs a flat response from near DC to 2.4 kHz, does not.

The baseband path (the DMR set-up: the flat discriminator copy to receive, the 4FSK PHY's outer symbols to
transmit) carries it both ways. That is how DM32-dstar carries D-STAR's 4800-baud GMSK, and how C4FSK 9600 already
works here. RadioFoundry's own spec lists 9600-baud FSK as needing a flat path (aprs.md, "Future").

## What the radio does now (patch 0014)

GFSK 4800 runs on the baseband path, as RadioFoundry's own P25 does (`modem-hrc7000.md` 10): transmit was an air
interface session with `pkt_air_gfsk4800` (the PHY's outer symbols at 1.2 kHz; since 2026-12-08 DM32-packet builds
with `CONFIG_PKT_GFSK_SOFT` and sends it from the software modulator keyed in FM, docs/C4FSK-SOFT-SHAPING.md), receive is the receive tap
(`hrc_baseband`, the DMR-set-up copy) into `pkt_gfsk_rx`. RadioFoundry's soft modem decodes the same capture 3/3
only when told the copy's gain (`tests/decode_air_s8.c`), which the DM-32's tap reports as unknown.

Later finding on the transmit side: the DM-32's FM transmit audio goes through the HR_C7000's codec into the FD6818's
audio input, and the FD6818 modulates (`radio_dm32.c`, `afsk_tx_route`). The flat job cleared only the HR_C7000's
FM_BANDWIDTH bits. FD6818 0x2B's transmit filter bits and 0x7E were tried without effect; its microphone AGC (0x19)
and compander (0x29) were not, and the inter-chip audio coupling is unmeasured.
