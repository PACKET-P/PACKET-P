<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# FSK tap receivers: CPU (TODO 14)

Branch `fsk-cpu`, 2026-12-09. The FSK tap receiver (`src/pkt/pkt_gfsk.c`: 9600GI, 9600G, 19200CI at 24 kHz, 4800GI
at 8 kHz) now does about a fifth of the work it did, and decodes 1-2 dB better in simulation. 9600CI (the air
session's soft modem) is unchanged; a tap receiver for it exists behind a switch, off (below).

## What changed

Before: the low-pass interpolated x4 (24 kHz) or x6 (8 kHz) to 10 points a symbol, 12 or 8 taps each, and every
point went through the envelope trackers, the slicer and a Dire Wolf style DPLL. At 9600 baud that is 96,000 filtered
points a second for 9,600 symbols.

After: the receiver works at the symbol instants only, as `pkt_qpsk.c` already did (its matched filter evaluated only
at Gardner's two instants a symbol, from a fine pulse table). That was the efficient receive path already in the
tree; this reuses its design for the FSK modes.

- The same low-pass response (the 48-tap Hamming-windowed sinc at 96 or 48 kHz) is tabulated at 8 instants between
  two input samples (`tools/gen_tables.py`: `lpf24p`, `lpf24pw`, `lpf8p`). The filter's output at any instant is one
  row: 12 (or 8) multiplies. Timing resolution: 1/20 symbol at 9600 from 24 kHz, 1/13 at 4800 from 8 kHz. 16
  instants decoded no better in the ladders and cost 192 B more RAM.
- Per symbol: the filter at the symbol instant (slicer, envelope, the 4-level tracker and equalizer, the preamble
  and the sinks as before). Only where the symbol moved (the step over half the amplitude) is the instant half a
  symbol earlier filtered too, for Gardner's error `(y[k-1/2] - mid)(y[k-1] - y[k])`, scaled by the amplitude. With no
  transition Gardner says nothing, so about 1.5 filter evaluations a symbol on data and noise.
- Timing loop: proportional, the share of the measured offset taken out at each transition: 0.33 hunting (the old
  DPLL's 0.67 inertia), 0.055 in a frame. Clock steps are in 1/65536 sample, not a tenth of a symbol (pdn-soundmodem's
  own notes name its un-interpolated 1/10-symbol crossing as the reason its FSK clock can't be stiff).
- Envelope trackers at the symbol instants: attack 1/8 a symbol, decay 1/410 a symbol (the old trackers' rate over a
  symbol). An attack of 1/2 followed a clean signal's overshoots and lost G3RUH frames on pdn's files.
- CK803S details found with QEMU's hotblocks plugin: GCC keeps a filter loop at -O2 (8 instructions a tap); written
  out with the taps stored oldest first (positive offsets) it is 4. Two `int64_t` multiplies were `__muldi3` calls;
  now 32-bit. `__builtin_popcount` is a library call: the IL2P hunter's two popcounts a bit are now a bit-clearing
  test that gives up past the error limit (`pkt_il2p_rx.c`, the same result). The preamble check runs every eighth
  symbol.

## CPU (QEMU, CK803S instructions an input sample; `tests/csky/run.sh` on the VM)

| Mode (rate) | noise before | noise after | bursts before | bursts after |
|---|---:|---:|---:|---:|
| 9600GI (24 kHz) | 682.3 | 120.2 | 687.6 | 130.5 |
| 9600G (24 kHz) | 672.4 | 129.3 | 728.6 | 181.8 |
| 19200CI (24 kHz) | 813.9 | 186.2 | 917.5 | 290.9 |
| 4800GI (8 kHz) | 817.4 | 158.0 | 826.0 | 176.7 |
| 9600CI soft modem (8 kHz, unchanged) | 2091.5 | 2091.5 | 2044.0 | 2044.0 |
| 9600CI on the tap (8 kHz, option) | - | 256.9 | - | 348.5 |

Expected on the radio (estimate, to be measured with the idle loop as in TODO 14): the old pkt_gfsk was about 2100
cycles a sample at 24 kHz, 26 % of the CPU. Scaled by the instruction counts: 9600GI/9600G about 37 % -> 15 %,
19200CI 43 % -> about 19 %, 4800GI 15 % -> about 7 %. The rest of the listening load (the tap reads, the tick) is
unchanged.

## Decode ladders (`tools/fsk_ladder.sh` on the VM)

Channel model (test_air: Gaussian FM, the copy's low-pass, 20 ppm, either polarity, one random UI frame of 20-270
bytes a burst): frames decoded of 100 a point by SNR (dB) on the outer deviation. Identical frames and noise before
and after.

| SNR dB | 22 | 21 | 20 | 19 | 18 | 17 | 14 | 13 | 12 | 11 | 10 | 9 | 8 | 7 | 6 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 9600G before | 100 | 100 | 100 | 100 | 100 | 100 | 98 | 97 | 81 | 52 | 32 | 4 | 0 | 0 | 0 |
| 9600G after | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 98 | 93 | 83 | 50 | 14 | 4 | 1 | 0 |
| 9600GI before | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 97 | 53 | 13 | 4 |
| 9600GI after | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 99 | 90 | 54 | 7 |
| 19200CI before | 90 | 73 | 51 | 23 | 4 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 19200CI after | 99 | 97 | 82 | 56 | 29 | 9 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 4800GI before | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 99 | 99 | 94 | 51 | 14 | 3 | 0 | 0 |
| 4800GI after | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 100 | 93 | 37 | 10 | 1 | 0 |
| 9600CI (soft modem, both) | 100 | 91 | 72 | 43 | 16 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9600CI on the tap (option) | 100 | 99 | 97 | 97 | 52 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

pdn-soundmodem's own transmissions (its samples for modes 0, 2, 4; modes 1 and 3 rendered by the VM's patched
Samples tool), through the copy's low-pass to 24 or 8 kHz, peak at the outer deviation, noise added: frames of 50 a
point (10 frames, 5 noise draws) by SNR on the peak.

| SNR dB | 26 | 24 | 22 | 20 | 18 | 16 | 14 | 12 | 10 | 8 | 6 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 9600G before | 50 | 50 | 50 | 50 | 50 | 48 | 38 | 15 | 3 | 0 | 0 |
| 9600G after | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 35 | 7 | 1 | 0 |
| 9600GI before | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 49 | 31 | 7 | 0 |
| 9600GI after | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 47 | 16 | 0 |
| 19200CI before / after | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 4800GI before | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 37 | 2 | 0 | 0 |
| 4800GI after | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 47 | 18 | 0 | 0 |
| 9600CI (soft modem, both) | 50 | 50 | 50 | 50 | 20 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9600CI on the tap (option) | 50 | 50 | 43 | 8 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |

19200CI decodes none of pdn's mode 1 render before or after (preambles seen, no sync found): a mismatch between that
render and the radio's receiver, not this change; the radio decodes the MMDVM_HS hat's 19200CI on air (TODO 12).

Also run, after: `make -C tests test` (all pass), `make caps` (the radio's C4FSK captures), `tools/corpus_check.py`
(every expected count; QtSM RUH-4800 7 as before), `tools/g3ruh_interop.sh` (pdn decodes our G3RUH 10/10 to sigma
1000, 9/10 at 1200; the radio's receiver 10/10 to 1000, 5/10 at 1200). pdn's mode 0 file at peaks 1000, 3000 and
12000 without noise: 10/10 each (the old receiver also 10/10).

## 9600CI on the tap (option, off)

`pkt_gfsk_rx_init_c4_4800` and patch 0072 (`CONFIG_PKT_C4_TAP`) receive 9600CI on the tap at 8 kHz with the 4-level
receiver, as 19200CI is, instead of the air session's soft modem and framer: 257 instructions a sample against 2092.
It decodes the radio's own C4FSK captures frame for frame as the soft modem does (`make caps` checks both) and the
channel model about 2 dB better, but pdn's c4fsk9600 render 2-4 dB worse. The fixed equalizer can't suit both: off
suits the Gaussian channel model, -16/256 pdn's pulse, and each setting loses badly on the other. Left off in build.sh
until it has an adaptive equalizer (pdn's C4fskModem uses a 5-tap NLMS one for the same reason). Try it:
`./build.sh CONFIG_PKT_C4_TAP=y`.

## Resources (the default image, build.sh)

| | before (f345681) | after | delta |
|---|---:|---:|---:|
| FLASH | 634,904 B | 635,676 B | +772 B |
| RAM | 203,488 B | 203,848 B (96.40 %) | +360 B |

The RAM is `pkt_gfsk_rx_t` (756 -> 868 B: the 8-instant table, 96 taps, in place of the 48) and pkt_gfsk's SRAM
code (`.ramfunc` 1,102 -> 1,348 B: the filter written out).

## References

pdn-soundmodem (`ref/pdn-soundmodem`, GPL) was read: `FskModem.cs` and `C4fskModem.cs` use the Dire Wolf structure
at 48 kHz (low-pass, envelope slicer, DPLL at 10 points a symbol) plus seven-phase timing diversity, so they are not a
cheaper design to borrow. Its notes on the un-interpolated crossing and on C4FSK's equalizer informed this. No code
was copied.

## Open

- Measure the listening load on the radio (idle loop, as TODO 14), all four tap modes, and decode against the hat.
- 9600CI: an adaptive equalizer for the tap receiver, then turn `CONFIG_PKT_C4_TAP` on (the biggest remaining
  saving: about 28 % -> 5 % by the same scaling).
- The per-sample loop is now 11 of the ~120 instructions at 24 kHz; working on whole blocks of the tap could save it.
- pdn's 19200CI render not decoding (above).
