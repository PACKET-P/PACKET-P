<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Two-radio packet test in DM32EMU

`dm32emu-packet.patch` applies to DM32EMU at 5a4f592 ("Keep IQ receivers alive across firmware reloads").
It makes the emulator carry packet audio from one radio to another, so the DM-32UV packet firmware can send a frame
from emulated radio A to emulated radio B. `ci/build-tools.sh` builds the patched emulator; `tools/extended.sh emu`
runs the test (CI: the extended tests workflow).

## What the patch models

- **Prompt FIFO** (RadioFoundry `docs/spec/modem-hrc7000.md` 8.4). The CPU writes bytes to modem RAM
  `0x16000980..0x160009BF`, and every 64 bytes make one chunk of 32 int16 samples (low byte first).
  - The FIFO holds two chunks. A free-running 4 ms clock (32 samples at 8 kHz) frees the half that just played and
    starts the next one.
  - `AUDIO_CONTROL` (`0x11000080`) is now routed to the modem. Before the patch it read 0 and dropped writes.
  - b31 (FIFO full) is computed and read-only. From empty, two pushes set it. In steady state it clears every 4 ms
    and the next push sets it again. A push while the FIFO is full is dropped and counted.
- **FM transmit from the FIFO.** While the emulator's FM transmit is active and `AUDIO_CONTROL` b7 is set, the FIFO's
  8 kHz output modulates the carrier (silence where it runs dry). Without b7, the old mic / 1 kHz tone path is used
  as before.
- **Deviation scale (a modelling assumption).** Prompt audio uses 32768 = 1800 Hz full scale. That is the same scale
  as the receive discriminator (`C4fmFrontend`) that fills the FM RX RAM halves at 0x4E0. So a sample pushed at A
  comes back at B with the same value; the unit test measures an error of 0.
  - `FM_DEV_COEF` is not used.
  - With the DM-32UV's `amp_per_level = 9`, packet audio arrives at B at only about 450 (AFSK, QPSK) and 180 (GFSK)
    peak.
- **FM modulator phase.** `FmFrontend::modulate` now steps the phase before it emits each IQ sample instead of after,
  so the receive discriminator, which integrates over 30 IQ samples, recovers each audio sample exactly. The FM
  loopback test is unaffected.
- **No filters.** `FM_BANDWIDTH` (band-pass b6, pre-emphasis b4) has no effect, so "flat" and normal TX/RX are the
  same here.
- **Additions:**
  - `Machine::set_mic_test_tone(bool)`: the idle mic is a 1 kHz tone (default, unchanged) or silence.
  - `Machine::set_fm_tx_tap()`: a hook on the transmit audio.
  - `Machine::modem()`: FIFO counters.
- **`tests/test_prompt_fifo.cpp`** checks the b31 behaviour, then sends 1 s of a 1200 Hz tone from one machine's FIFO
  and compares it with the other machine's FM RX RAM, sample for sample.
- **`dm32dual`** (`src/dual_main.cpp`, built next to `dm32emu`): two machines on one `VirtualRfIqChannel`, with A's
  UART0 on `--tcp-a PORT` and B's on `--tcp-b PORT`. It always steps whichever CPU is behind in emulated time.
  - The idle mic is silent by default; `--mic-tone` brings the 1 kHz tone back.
  - Other options: `--symbols ELF` (for the idle skip), `--stats-every S` (RF and FIFO counters), `--tx-audio FILE`
    (A's modulating audio as s16le 8 kHz).

## Running the test

```
tools/docker-run.sh -o build/extended 'tools/ci.sh prepare && tools/extended.sh tools emu'
# or, where ci/build-tools.sh's tools and the image are built:
sh emu/run_dual.sh 6 7 5          # by hand: modes 6 7 5 4 by default
```

`run_dual.sh` starts `dm32dual` (`build/ci-tools`, or `EMU=`) with the image in `build/rf/build/dm32` (or `FW=`),
waits for boot, then runs
`pkt_e2e.py`, which:

1. Sets up both radios over the debug link: test call M0AAA on A and M0BBB on B, KISS on, APRS receive on, region
   custom, APRS frequency 145.500 MHz. The built-in codeplug's channel 1 is Simplex 145.500 FM, so B's selected
   channel already sits on the APRS frequency.
2. Sends KISS SETHW `C0 06 <mode> C0` to both radios.
3. Sends a KISS data frame `C0 00 <AX.25 UI from M0AAA-1> C0` into A's port.
4. Waits for the same frame on B's port, then prints A's and B's `aprs.*` counters.

## Results (2026-12-06)

| Mode | Result |
|---|---|
| 6 AFSK 1200 | received |
| 7 AFSK 1200 IL2P | received |
| 5 QPSK 3600 | received |
| 4 GFSK 4800 | received with the silent idle mic. With the 1 kHz tone it fails (see below). **Since 2026-12-08 not received:** 4800GI now sends from the software modulator and receives on the receive tap (`CONFIG_PKT_GFSK_SOFT`), which the emulator doesn't model (B never starts listening; checked 2026-12-09) |
| 3 C4FSK 9600 | not received: blocked by a firmware bug; with a workaround, A sends but B decodes nothing (see below) |

**GFSK with the tone.** A keys up for about 25 ms before it routes the FIFO, and in that time it sends the
emulator's 1 kHz mic tone. B receives that tone at 13333 peak, against GFSK at 180. Replaying A's transmit audio
through the firmware's own `pkt_gfsk_rx` on the host:
- Keeping the first 30 ms (the tone) gives no sync; skipping it decodes the frame.
- The cause is the envelope trackers' decay in `pkt_gfsk.c` `point()`. Arithmetic `>> 12` rounds hi and lo
  differently, so the slicer midpoint sits at about -2000 (x16 units) for most of the 300 ms preamble: about 70 % of
  the GFSK amplitude.
- This is a firmware weakness for a weak signal after strong audio. The tone itself is an emulator artefact.

**C4FSK 9600, firmware bug.** With receive on, the radio holds a C4FSK receive air session open on the APRS
frequency.
- `aprs_rf_start` switches the board to FM (`hrc_dmr_leave` suspends the session).
- `pkt_air_open` then returns early because the session is already open, so the board is never put back in DMR.
- `key_tx` keys an FM carrier and `air_tx_begin` refuses, so the job fails with `rf_fail=no_afsk`. It is retried 3
  times.
- With receive off on A (`aprs set rx 0`), A sends (`rf_sent` +1, 0.5 s of PHY IQ), but B decodes nothing. The
  emulator never raises SYS bit 12 (`SYS_PHY_RDY`), which `hrc7000_air.c` uses for its slot boundaries, so its PHY
  path is not modelled well enough for air sessions.

## Limits

- No AF filters, pre- or de-emphasis, limiter, noise or level-dependent effects. The deviation scale is assumed, not
  measured.
- The FIFO write counter never resyncs (`AUDIO_BUFFER_CLR` is not modelled), and the half alignment the firmware's
  200 us settle guards against is not modelled.
- The emulator's FM TX still needs the FD6818 in TX (`state 0xC1FE`) with bandwidth `0x3028` or `0x4008`.
- DMR PHY / air-session timing is incomplete (no `SYS_PHY_RDY`).
