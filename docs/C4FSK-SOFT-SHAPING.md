<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# 9600CI (and 4800GI) transmit: software pulse shaping

The DM-32 draws its 9600 C4FSK signal in software rather than letting the HR_C7000 shape it. This note says why, how
it works, how well it does, and how to switch back. 4800GI does the same since 2026-12-08 (`CONFIG_PKT_GFSK_SOFT`, on in DM32-packet's
build; see its section near the end).

| Patch | What |
|---|---|
| 0037 | Software Gaussian shaping, inside the chip's physical layer (the first version) |
| 0040 | The bench tools behind a build switch, `CONFIG_PKT_BENCH` |
| 0041 | The transmission keyed in plain FM instead, with no physical layer (the default since) |
| 0042 | Bench only: a per-interrupt profile of a transmission |
| 0043 | No receiver readings during a burst (they stalled the modulator every 25 ms) |
| 0046 | 4800GI on the same path, behind `CONFIG_PKT_GFSK_SOFT` (off by default) |

## The problem

Connecting from the radio to an MMDVM_HS hat in 9600CI often needed retries. The hat counted many frames it could
not correct, even on a strong signal. In the other direction, hat to radio, it was clean.

## The cause: the chip's DMR pulse

- The HR_C7000's physical layer shapes 4FSK with DMR's root-raised-cosine pulse (roll-off 0.2), always. The
  datasheet has no transmit filter setting.
- A root-raised-cosine pulse only gives a clean eye with the matching filter at the receiver. DMR radios have it. A
  packet receiver like the hat's ADF7021, or a NinoTNC, has none: it slices the demodulated signal directly.
- NinoTNC sends and expects a Gaussian pulse of BT 0.6 (Nino's simulator `gauss4fsk_9600.ini`; M0LTE's soundmodem
  matches it). An ideal BT 0.6 pulse spreads the levels by only about
  31 Hz at the symbol centre, so it isn't the limit.
- The deviation was not wrong. An alternating preamble through root-raised cosine peaks about √2 higher than the
  outer level, which looked like over-deviation on the SDR. (A first "fix" that lowered the deviation was wrong and
  was withdrawn.)

## How it works

- The two-point modulator's bias register, SIG_CENTER (modem register 0x11000108), moves the carrier. On the DM-32,
  bits 23:16 are the live byte: DC coupled, about 29-31 Hz a step at DC and 26 Hz a step flat from 1 to 4.8 kHz.
  28.7 Hz a step is used. Bits 31:24 move nothing. This is not the 8 kHz audio path: the bias is written directly.
- A 125 kHz timer interrupt (TIMER_AFSK) writes the bias every 8 µs: the sum of the five symbols around that moment,
  each through a Gaussian pulse of BT 0.6 (32 phases a symbol). It ran at 40 kHz (every 25 µs) until patch 0119.
  The bias holds each value until the next tick, with no filter after it, so the steps' images ride on the carrier as
  sidebands at the tick rate. A faster tick puts them further out and makes them weaker. The cost is the CPU while
  sending: about 28 %, against 11 % at 40 kHz.
- The symbol timing comes from the free-running 84 MHz clock, not from counting ticks, so a late tick doesn't slip
  the symbol rate (a tick-counted stream ran at 4791 symbols/s).
- **Keyed in FM (the default, patch 0041):** a 9600CI job keys the radio in plain FM with no sub-tone, the board
  already being in FM for the clear-channel wait. The microphone is muted and the chip's own modulation turned to
  nothing (RF_MOD_BIAS's amplitude bytes 0), and the timer draws the job's symbols straight from its buffer, TXDELAY's
  preamble included, then stops itself. No physical layer and no slot interrupt are involved. Code:
  `hal_afsk_t.c4_start` (`platform/hrc7000/hrc_afsk.c`) and `platform/hrc7000/air_softtx.c`; the job in
  `core/radio/radio_sm.c`. The DM-32's bias byte and step are in its board file (`c4_shift = 16`,
  `c4_hz_x10 = 287`).
- **No receiver readings during a burst (patch 0043):** the radio task reads the RF chip's signal strength and noise
  every 25 ms, and on the DM-32 each register read is a bus frame with interrupts off (about 185 and 140 µs). That
  stalled the modulator for most of a symbol every 25 ms. The readings are skipped while a burst goes out (nothing
  uses them while transmitting). The longest stall fell from 197 to 98 µs; what's left is the operating system's
  1 ms tick (60-98 µs).
- **Stuck timer:** the interrupt controller acts on a rising edge only, so a request still raised when the handler
  returns leaves the timer silent. The handler clears the request until it stays clear, and the transmit job's
  busy check restarts the timer if no tick has come for 2 ms.

CPU cost while transmitting: about 10%. The handler takes 2.6 µs on average and 9.8 µs at most.

## The signal

![9600CI as transmitted: eye diagram, FM levels and RF spectrum from an RTL-SDR](screens/eye_9600CI.png)

The default path (software shaping keyed in FM) as transmitted by build p71 at 500 mW, from an RTL-SDR recording
(how it was made: [EYE-DIAGRAMS.md](EYE-DIAGRAMS.md)). Over the frames of 4 bursts: outer levels at ±2.65 kHz,
inner levels at 0.34 of the outer, and a 99% bandwidth of 8.8 kHz.

Earlier captures compared the transmit paths, with the radio on 438.800 MHz into a dummy load, data part only:
software shaping keyed in FM (the default), software shaping inside the physical layer (patch 0037's version), the
chip's own DMR pulse (before patch 0037) and the hat. At the symbol centre:

| Signal | Level spread (std dev) | Worst-case opening | Opening, 1st to 99th percentile | 99% bandwidth |
|---|---|---|---|---|
| Software Gaussian keyed in FM | 96 Hz | 65% | 74% | 8.5 kHz |
| Software Gaussian in the physical layer | 183 Hz | 16% | 44% | 8.8 kHz |
| Chip DMR pulse | 363 Hz | 0% | 14% | 9.8 kHz |
| Hat | 38 Hz | 83% | 90% | 8.5 kHz |

The opening is the narrowest gap between neighbouring levels, as a share of the level spacing (about 1.7 kHz). The
chip's pulse also puts its outer levels about 12% high (±2.8 kHz against ±2.5) and smears its crossings across the
symbol, so a receiver that times itself from them, as the hat's does, samples away from the best moment.

## Weak signals

![Symbol error rate against C/N for the three transmit paths](screens/c4fsk_weak_signal.png)

The same captures, data only, with noise added in software at each signal level (the same noise for every path),
then FM-demodulated and hard-sliced as a simple receiver would, with two post-detection filters: wide (A, 7.2 kHz)
and narrow (B, 3.6 kHz). Signal level for a 1% symbol error rate:

| Transmit path | Receiver A | Receiver B |
|---|---|---|
| Software Gaussian keyed in FM | **15.6 dB** | **9.8 dB** |
| The same, before patch 0043 | 16.3 dB | 10.3 dB |
| Software Gaussian in the physical layer | 18.9 dB | 13.7 dB |
| Chip DMR pulse | 19.4 dB | 10.3 dB |

- Against a wide receiver the FM-keyed path needs about 4 dB less signal than the chip's pulse; against a narrow
  one, about 0.5 dB less. A narrow filter partly undoes the chip's pulse (it acts a little like DMR's matching
  filter), which is why the gap closes there.
- The FM-keyed path has no error floor: no errors from 22 dB up. The chip's pulse keeps making errors at strong
  signals (0.3% with receiver A, 0.1% with B), its leftover inter-symbol interference, which matches the hat's
  uncorrectable frames at -47 dBm.
- Limits: a model receiver with ideal timing and thresholds, not the hat's chip; about 1,600-1,900 data symbols per
  path with 10 noise runs each, so rates under about 1e-4 aren't resolved. C/N is measured in 12.5 kHz.

## Results on the air

Radio to the hat, connects to the node at 2E0SIP-7 on 438.800 MHz (a strong signal, so these show reliability, not
margin):

| Transmit path | TXDELAY | First-time connects | Frames the hat couldn't correct |
|---|---|---|---|
| Chip DMR pulse | 300 ms | 6 of 10 | 9 |
| Software Gaussian in the physical layer | 300 ms | 19 of 20 | 2 |
| Software Gaussian in the physical layer | 150 ms | 10 of 10 | |
| Software Gaussian keyed in FM | 300 ms | 20 of 20, then 8 of 8 after patch 0043 | 1 in 61 |

With decoder busy detect on both ends as well (patch 0038, hat firmware 0.2.2), the physical-layer version got 40 of
40 first time.

## The switch

- Keyed in FM is the default at every start. It isn't in the menus.
- The debug link picks the path until the next restart, and reports the last transmission's figures:

  ```python
  import rfoundry_debug as R
  d = R.DebugLink('/dev/ttyUSB0')
  d.air_soft()          # read: mode, ticks, interrupt time, underruns, ...
  d.air_soft("fm")      # software Gaussian keyed in FM (the default; True works too)
  d.air_soft("phy")     # software Gaussian inside the physical layer (patch 0037's version)
  d.air_soft("chip")    # the chip's DMR pulse (False works too)
  ```

- 4800GI uses the software modulator too in DM32-packet's build (`CONFIG_PKT_GFSK_SOFT=y`, below); an image built
  without the switch sends it through the chip.

## 4800GI (`CONFIG_PKT_GFSK_SOFT`, on in DM32-packet's build since 2026-12-08)

4800GI has the same problem: the chip sends it through its DMR transmit on the outer two levels, so it gets the
root-raised-cosine pulse too. Built with `CONFIG_PKT_GFSK_SOFT=y`, a 4800GI job goes out the way 9600CI does, keyed in
FM by the software modulator, with NinoTNC's GFSK 4800 pulse: Gaussian BT 0.5 (Nino's simulator,
`gauss2fsk_4800.ini`) at ±1.2 kHz. The BT 0.5 table is only compiled in with the switch (324 bytes). Receive is
unchanged. `hal_afsk_t.c4_start` takes the pulse's BT, so the job passes its profile's (60 for C4FSK, 50 for GFSK).
Host test: aprsRadioTestPktGs (aprsRadioTest built with the switch on).

Made the default on 2026-12-08: on an RTL-SDR the chip's 4800GI ran ±1777 Hz at the symbol instants (+48 % over
NinoTNC's ±1200 Hz, baud/4) and 7.2 kHz occupied bandwidth; the software modulator ±1197 Hz and 5.2 kHz (frame
only), with a clean eye once past its key-up ramp. Both decode 20/20 at the MMDVM_HS hat.

![4800GI as transmitted: eye diagram, FM levels and RF spectrum from an RTL-SDR](screens/eye_4800GI.png)

The software Gaussian as transmitted by build p71 (where it is the default), from the same RTL-SDR recording:
±1.2 kHz at the symbol instants and a 99% bandwidth of 5.2 kHz over the frames. The earlier comparison captures:

| Signal | Level spread (std dev) | Worst-case opening | Opening, 1st to 99th percentile | Levels | 99% bandwidth |
|---|---|---|---|---|---|
| Software Gaussian BT 0.5 keyed in FM | 117 Hz | 68% | 79% | ±1.2 kHz | 5.2 kHz |
| Chip DMR pulse (the default) | 239 Hz | 26% | 60% | about ±1.37 kHz | 6.5 kHz |
| Hat | 64 Hz | 86% | 89% | ±1.12 kHz | 5.0 kHz |

The software capture was at about half the chip capture's signal level, so if anything the comparison flatters the
chip's pulse. On the air (switch on): 4 of 4 connects to the hat first time.

**Weak signals:** the same simulation as for 9600CI (data only, noise added in software, a hard slicer with one
threshold), with about 2,200-4,200 data symbols per path:

![4800GI symbol error rate against C/N](screens/gfsk4800_weak_signal.png)

| C/N (12.5 kHz) | 8 dB | 10 dB | 12 dB |
|---|---|---|---|
| Software, ±1.2 kHz, receiver A / B | 6.9% / 0.23% | 3.0% / 0.02% | 0.87% / 0 |
| Chip pulse, ±1.37 kHz, receiver A / B | 5.2% / 0.09% | 2.1% / 0.02% | 0.65% / 0 |
| Software, deviation scaled to the chip's, receiver A / B | 4.6% / 0.06% | 1.7% / 0 | 0.37% / 0 |

For 4800GI the chip's pulse comes out slightly ahead (about 0.5-1 dB), and that is its deviation, not its shape: it
sends about 14% wide (±1.37 kHz against NinoTNC's ±1.2), worth about 1.1 dB to an FM receiver, at the cost of a 25%
wider signal (6.5 kHz against 5.2). Scaled to the same deviation, the software pulse matches it with the narrow
receiver and beats it with the wide one. With only two levels far apart, the chip's interference matters much less
than for 9600CI's four. So for 4800GI the software path buys a clean, on-target, narrower signal, not weak-signal
margin; that and the unchanged default are why it stays behind the switch.

## Bench tools (`CONFIG_PKT_BENCH`)

None of these are in a normal image:
- **`DL_CHIP_SOC_WAVE`:** writes a step, sine or square into a SoC register for a while.
- **`DL_CHIP_SOFT_C4`:** a whole C4FSK burst written into SIG_CENTER with interrupts off (radio keyed with the
  debug link's PTT).
- **The modulator registers** opened to the debug link's register window.
- **Extra figures** from the software modulator: chunk sizes, the longest run of one symbol, the timer's state at the
  end.
- **Interrupt profile (patch 0042):** during an FM-keyed transmission every other interrupt handler is wrapped and
  timed by source, and every gap over 60 µs between ticks is logged. Read `hrc_softtx_prof`, `hrc_softtx_gaps` and
  `hrc_softtx_ngaps` at their addresses (from `nm` on the ELF) with the debug link's memory read.

To build with them:

```sh
./build.sh CONFIG_PKT_BENCH=y
```

Python: `d.soc_wave(...)`, `d.soft_c4(...)`; both answer "bad argument" on an image without the bench.
