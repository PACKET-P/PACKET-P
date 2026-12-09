<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# pkt_gfsk: adaptive equalizer, and the hot-tap G3RUH fix

Branch `adaptive-eq` from main 0f47458, 2026-12-09. Two changes to `src/pkt/pkt_gfsk.c`:

1. A G3RUH (9600G) regression seen on air with 0f47458, now fixed (below).
2. An adaptive symbol equalizer for the 4-level receivers (19200CI, and 9600CI on the tap). With it the 9600CI tap
   receiver is as good as the soft modem on pdn-soundmodem's pulse and better on the channel model, so `build.sh`
   now defaults `CONFIG_PKT_C4_TAP=y`.

## 1. G3RUH on a hot tap

On the radio (image p76) connected sessions against the hat in mode 0 lost about half the hat's frames. 9600GI,
19200CI and 4800GI all passed 10/10, but IL2P's RS hides extra bit errors.

**Cause.** The radio's 24 kHz tap runs near full scale: the hat's G3RUH sits near +-19,000 counts and its peaks clip.
The Gardner timing error's terms were clamped at a fixed 16,383 counts, and the amplitude used to scale them was
capped there too. On a signal that hot the loop's gain fell to under half, and about one G3RUH frame in ten failed
even without noise. Simulated at 6,500 counts a kHz: 0f47458 decoded 40-49 of 50 at every SNR from 26 dB down.

**Fix.** Each term is limited to four amplitudes before it is scaled (`norm_a`), and the amplitude may reach 32,767.
The products stay within 32 bits at any level.

**Found on the way.** On the radio's own C4FSK captures, the Gardner step ran only where two neighbouring symbol
samples differed by half an amplitude. A clean alternating preamble sampled on its crossings (both samples near the
middle) never moved the loop, so the frame was missed. It is now gated at 1/16 of an amplitude, which costs about
20 instructions a sample at 24 kHz.

**Captures.** Radio 1 sent eight p76diag captures. Only `g3_03` holds a clean frame; the other seven are channel noise
for their whole 1.74 s (no quiet carrier anywhere), so no receiver can decode them offline. On g3_03: the old
receiver (before fsk-cpu) 1 frame, 0f47458 0, now 1. It is `tests/caps/g3ruh_hat.s16`, checked by `make caps`.
test_air's `hot_tap` check (G3RUH at 6,500 counts a kHz, 300 ppm, 20 of 20) pins the level case.

## 2. The adaptive equalizer (4 levels)

- 5 taps on the symbol samples; the decision is two symbols late. The centre tap is fixed at one: the tracked levels
  hold the scale and offset, and the side taps only the ISI.
- Decision-directed LMS, normalized by the amplitude, step 2^-6, **only inside a frame**. On noise between bursts the
  taps would walk anywhere. On the preamble, where outer symbols alternate, only the taps' sum is visible, and it
  trades against the tracked outer level and wanders. Both were measured: adapting in either case ruined the channel
  model.
- **Taught on the sync.** When the IL2P hunter takes a sync, three LMS passes over its 16 known symbols (all outer,
  not alternating; data-aided) set the taps before the header is decided. Without this most of pdn's losses were
  bad headers. The idea of passes over the first symbols comes from pkt_qpsk's equalizer.
- Out of a frame the taps drift back to their start (2^-9 a symbol), so the next frame of a key-up keeps them.
- The adaptive taps take up the ISI, so the low-pass can cut noise harder: 6.5 kHz for 19200CI (was 8 kHz with a
  fixed 24/256 3-tap equalizer) and 3.2 kHz for C4FSK 9600 (was none past the copy's own). Both start from no ISI.
- The same equalizer on the 2-level modes (9600G, 9600GI, 4800GI) was tried. It gained 1-3 dB on the channel model
  but lost 1-2 dB on pdn's files and dropped G3RUH frames at high SNR with the fast step. Not kept.

## Decode ladders (`tools/fsk_ladder.sh`, before = main 0f47458, after = this branch)

Channel model, frames of 100 by SNR on the outer deviation:

| SNR dB | 22 | 21 | 20 | 19 | 18 | 17 | 16 | 15 | 12 | 11 | 10 | 9 | 8 | 7 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 19200CI before | 99 | 97 | 82 | 56 | 29 | 9 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| 19200CI after | 100 | 100 | 100 | 100 | 99 | 92 | 76 | 21 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9600CI soft modem | 100 | 91 | 72 | 43 | 16 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9600CI tap before (fixed) | 100 | 99 | 97 | 97 | 52 | 12 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9600CI tap after | 100 | 100 | 99 | 95 | 77 | 30 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9600G before | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 93 | 83 | 50 | 14 | 4 | 1 |
| 9600G after | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 94 | 83 | 49 | 17 | 4 | 1 |
| 9600GI before | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 99 | 90 | 54 |
| 9600GI after | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 98 | 99 | 89 | 51 |
| 4800GI before | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 100 | 93 | 37 | 10 | 1 |
| 4800GI after | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 100 | 99 | 100 | 91 | 41 | 10 | 2 |

pdn-soundmodem's transmissions with noise, frames of 50 by SNR on the peak:

| SNR dB | 26 | 24 | 22 | 20 | 18 | 16 | 14 | 12 | 10 | 8 |
|---|---|---|---|---|---|---|---|---|---|---|
| 19200CI before | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 19200CI after | 50 | 50 | 50 | 50 | 48 | 15 | 0 | 0 | 0 | 0 |
| 9600CI soft modem | 50 | 50 | 50 | 50 | 20 | 0 | 0 | 0 | 0 | 0 |
| 9600CI tap before (fixed) | 50 | 50 | 43 | 8 | 1 | 0 | 0 | 0 | 0 | 0 |
| 9600CI tap after | 50 | 50 | 50 | 48 | 18 | 1 | 0 | 0 | 0 | 0 |
| 9600G before / after | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 35 / 33 | 7 / 8 | 1 / 1 |
| 9600GI before / after | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 47 / 49 | 16 / 18 |
| 4800GI before / after | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 50 / 50 | 47 / 45 | 18 / 15 | 0 / 1 |

19200CI now decodes pdn's mode 1. It decoded none before: pdn's wider pulse through the radio's chain leaves ISI the
fixed equalizer couldn't take out. The 9600CI tap matches the soft modem on pdn's pulse within a frame or two, and is
1-2 dB better on the channel model. The 2-level modes are unchanged within noise.

Hot tap (`LADDER_CPK=6500 LADDER_PPM=300`, frames of 50): 9600G 50 at every SNR from 26 to 13 dB (0f47458: 40-49),
9600GI, 4800GI, 19200CI and the 9600CI tap all full down to 18 dB. The soft modem reads 0 there only because the
ladder hands it the 1000-count gain.

Also run: `make -C tests test` (all pass), `make caps` (the radio's C4FSK captures, both receivers; g3ruh_hat),
`corpus_check.py` (every expected count; QtSM RUH-4800 6, count unknown, was 7), `g3ruh_interop.sh` (pdn decodes ours
10/10 to sigma 1000; the radio's receiver 10/10 to 1000, 6/10 at 1200).

## CPU (`tests/csky/run.sh`, CK803S instructions an input sample listening; noise / bursts)

| Mode | 0f47458 | this branch |
|---|---:|---:|
| 9600GI | 120 / 131 | 141 / 152 |
| 9600G | 129 / 182 | 151 / 204 |
| 19200CI | 186 / 291 | 296 / 430 |
| 4800GI | 158 / 177 | 186 / 205 |
| 9600CI tap | 257 / 349 | 418 / 534 |
| 9600CI soft modem | 2092 / 2044 | (not used by default now) |

The 2-level modes pay about 20 instructions a sample for the wider Gardner gate. The 4-level modes pay for the
equalizer's five taps and their LMS step each symbol. Scaled from the radio's measured p76 loads, roughly: 9600GI
8 -> 10 %, 9600G 11 -> 13 %, 19200CI 14 -> 22 %, 4800GI 8 -> 9 %, 9600CI 20 % (soft modem) -> about 5 %.

## Resources (build.sh image, CONFIG_PKT_C4_TAP=y)

| | main 0f47458 | adaptive-eq | delta |
|---|---:|---:|---:|
| FLASH | 636,908 B | 637,912 B | +1,004 B |
| RAM | 203,872 B | 204,440 B (96.68 %) | +568 B |

`pkt_gfsk_rx_t` grows to 956 B (the 32-symbol ring for the sync teaching and the taps); the rest is pkt_gfsk's SRAM
code.

## References

pdn-soundmodem's `C4fskModem.cs` (GPL, read only) uses a 5-tap NLMS equalizer for the same reason; nothing was
copied. The structure here (fixed centre tap with tracked levels, adapting only in frames, data-aided passes over the
sync) is our own; the passes idea comes from pkt_qpsk.c in this repository.

## Open

- On air: 9600G against the hat (the fix), 19200CI (new filter and equalizer: the hat at 3.3 and 5 kHz outer), and
  9600CI on the tap, with the CPU measured.
- The 2-level modes' Gardner gate could be narrowed again if the CPU matters more than the alternating-preamble case.

## On the radio (2026-12-09, radio 1, against the RP2350 node's MMDVM_HS hat 0.2.6)

Listening CPU by the idle loop's rate (receiver on against monitor on), the old receiver (p75) -> fsk-cpu (p76) ->
this (p77):

| Mode | p75 | p76 | p77 |
|---|---|---|---|
| 9600GI | 30.5 % | 8.3 % | 10.9 % |
| 9600G | 33.8 % | 11.2 % | 10.6 % |
| 19200CI | 47.0 % | 14.4 % | 18.0 % |
| 4800GI | 15.8 % | 8.0 % | 2.1 % (one reading; looks low) |
| 9600CI | 18.9 % (soft modem) | 20.4 % (soft modem) | 8.1 % on the tap |

Connected sessions with the node (10 command / reply round trips, tests in the session scratchpad sessmodes.py):

- p76: 9600GI, 19200CI, 4800GI 10/10; 9600G 6-9/10 with 4-15 link retries (the hot-tap timing bug above).
- p77: 9600GI, 9600G, 19200CI, 4800GI 10/10, no link retries, every hat frame decoded (9600G 23/23).
- p77, 9600CI on the tap: 10/10 replies but 20-23 of 23-36 hat frames decoded a session (missed syncs, no failed
  frames), 0-5 link retries; on the soft modem, same build: 23/23 decoded, no retries, three sessions of three. So
  build.sh keeps 9600CI on the soft modem (CONFIG_PKT_C4_TAP off) until the tap receiver catches the hat's syncs;
  captures of the hat's 9600CI on the tap (12, 9 decoded live) are being looked at.

Update (p78, main b599871 + c4tap-sync): the tap receiver's missed syncs were open-squelch noise before a burst
leaving the tracked outer levels far above the signal (reproduced with test_air's LADDER_LEAD); out of a frame the
envelope now falls at 1/128 a symbol. On air against the hat: 9600CI on the tap 23/23 hat frames decoded, no link
retries, three sessions of three; 19200CI, 9600GI, 9600G and 4800GI 23/23 too. build.sh turns CONFIG_PKT_C4_TAP on
again. Listening CPU on p78 (one run; the measure moves about +-4 points between runs): 9600GI 15.4 %, 9600G 12.6 %,
19200CI 15.1 %, 4800GI 11.2 %, 9600CI 12.3 %.
