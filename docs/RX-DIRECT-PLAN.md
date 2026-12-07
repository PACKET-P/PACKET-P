# A direct receive path: plan and findings

Status: planned, experiments not yet run (2026-12-07). The transmit side bypasses the HR_C7000's packaged processing
(docs/C4FSK-SOFT-SHAPING.md). This is the plan for doing the same on receive, and what the FD6818 programming guide
says about the limits.

## Why

- The baseband modes receive through the HR_C7000's FM receive copy at 8 kHz (`drivers/modem/hrc7000/hrc7000_air.c`
  rx_samples). That rate rules out receiving 9600-baud 2FSK (NinoTNC modes 0 and 2) and 19200 C4FSK.
- The soft modem (`core/air/air_softmodem.c`) emits nothing until a sync gives it timing. Patch 0045 worked around
  that for busy detect with a tone detector; a receiver with its own free-running timing loop wouldn't need it.
- We don't control the copy's decimation filter (its edge is near 3 kHz in the FM set-up).

## The receive chain on the DM-32

1. The FD6818 receives and demodulates the FM. Its audio output goes to the HR_C7000's AF ADC through the board's
   audio switch (GPIO 0x2F = 0). The HR_C7000 runs in AF mode in FM and in DMR alike (RF_MODE b24,
   `docs/spec/modem-hrc7000.md` 2.1): it never sees the radio signal itself. So the FD6818's audio bandwidth is the
   ceiling for any receive path on this board.
2. The HR_C7000's baseband samples at 38.4 kHz (HR_C7000 document 2, lines 14430, 15209), but the only documented
   route to the CPU is the FM receive recording block: two halves of 256 16-bit samples at 8 kHz (document 2
   section 7.2.2.3.2). No rate register; its clock appears to come from CLK_MGR 0x1C's 32 kHz divider (inferred).

## Candidate sources for a faster, direct read

| Candidate | What the docs say | Readable from a timer interrupt? |
|---|---|---|
| A. PHASE_OUT, 0x11000128 | The largest and smallest 14-bit AF phase (b29:16, b13:0), "read in real time"; about 1 count per Hz; ±1216 receiving DMR. The window it covers is undocumented | Yes, one register load (not yet in the debug link's register window) |
| B. A faster FM receive copy | CLK_MGR 0x1100001C's 32 kHz numerator; halving it might give a 16 kHz copy (inferred), or break the ADC resampler | No new reader: the same copy, faster |
| C. Undocumented status registers 0x1C0-0x1FC | PHY_RECEIVE_STATE 0x1C0 only named | Possibly; read side effects unknown |
| D. The MCU's own ADC (10-bit, 200 ksps) | Only useful if the FD6818's audio reaches a channel: unlikely | Yes |

Ruled out: the codec ADC (microphone only), FD6818 register reads (no sample register; 150-190 µs each with
interrupts off), the DMR PHY's soft values (need a DMR sync), DMA (none reaches SRAM).

## The FD6818 (programming guide REV.1.0.0, /home/matthew/devel/DM32/FD6818.pdf)

The PDF is a programming guide, not a full datasheet: no electrical specifications, no audio bandwidth or sample
rate. Its register map is the one with the state word at 0x03 (as `fd6818sh.c` uses on other radios); the DM-32
driver's map has it at 0x30. Many addresses agree (0x38/0x39, 0x43, 0x47, 0x4F, 0x65, 0x67, 0x73), some clearly
don't (0x2B, 0x24), so everything below is "the guide says", unverified on the DM-32.

- **Channel filter, 0x43:** [14:12] 1.7-4.5 kHz, doubled in wide mode (bit 5) to 9 kHz at most; [11:9] a separate
  bandwidth used on weak signals. **Every value we write drops to 1.7 kHz on weak signals** (FM 0x4008/0x3028, DMR
  0x4048, set-up B 0x3048), narrower than 9600CI's ±2.5 kHz deviation. The guide's own DMR word keeps them equal
  (0x7E08). The first thing to test.
- **AF output, 0x47:** our 0x0140 has the same mode field as the guide's "bypass for DMR" word (0x6140: the FM
  demodulator straight to AF out, skipping its high-pass, de-emphasis, low-passes and expander). If that holds, the
  de-emphasis seen on the HR_C7000's FM copy comes from the HR_C7000, not the FD6818.
- **AFC (0x73)** is on by default (about ±1.1 kHz, or 550 Hz in set-up B's word); usually unwanted for data.
- **Raw samples:** an I2S-style output (0x76[11]: I/Q or demodulated samples) exists, but needs three pins; only two
  FD6818 GPIOs are known to reach the MCU on the DM-32.
- **Hardware carrier detect:** the squelch state can be routed to an FD6818 GPIO (select 2 = SQ), which on the DM-32
  reach PTB27/PTB26: a DCD with no register reads, if 0x25-0x27 match the guide.
- **Transmit:** the microphone path has a DC filter and a ≤4.5 kHz low-pass, while the HR_C7000's bias measured DC
  coupled and flat to 4.8 kHz, so the HR_C7000's modulation likely doesn't enter there (inferred).
- **9600-baud 2FSK receive: unknown, not ruled out by the FD6818.** The channel filter goes wide enough and a
  no-filter audio path exists; the open questions are that path's output bandwidth and the HR_C7000 ADC behind it.

## Experiments, cheapest first

- **E0, tooling (bench build only):** add 0x1100011C, 0x11000128 and 0x110001C0-0x110001FC to the bench register
  window, and a `DL_CHIP_SOC_SAMPLE` command (read one register N times at a set rate with interrupts off, timed on
  the 84 MHz counter, return the words), modelled on `soc_wave`.
- **E1, how PHASE_OUT behaves:** sample it at 40 kHz for 50 ms during a modulated carrier (the hat's test pattern:
  C4FSK 1200 Hz square, GFSK 600 Hz square, or the 2400 Hz preamble). Follows the waveform within ~100 µs: a sample
  source. Steps every ~30 ms: a peak meter only. Changes only after a read: a hold-since-read register (midpoint
  usable).
- **E2, chain bandwidth:** PHASE_OUT max minus min against modulating frequency, with FD6818 settings varied (0x43
  wide / weak bandwidth, 0x2B). Decision: flat to about 5 kHz or more allows 9600-baud 2FSK; flat to 2.4 kHz is enough
  for today's modes.
- **E3, CLK_MGR:** during a tap, halve the 32 kHz numerator; measure the half interval and capture a tone; restore.
- **E4:** sample 0x1C0-0x1FC with and without a signal.
- **E5:** read the MCU ADC's channels with a strong modulated signal.
- **Separately, cheap and immediately useful:** the 0x43 weak-signal bandwidth on 9600CI receive (simulated weak
  signal and against the hat).

## If a candidate works: design sketch

- A sampling interrupt on TIMER_AFSK (receive and transmit never run together) at 38.4 kHz, the ADC's own rate:
  each tick stores PHASE_OUT's midpoint into a ring with a timestamp per block (about 4-5% CPU, estimated). With a
  faster copy (B) the existing half interrupt just comes more often.
- A `hal_baseband_t` provider at the new rate, chosen by a switch like the transmit side's (copy, the default, or
  direct), with a debug link command like `air_soft`.
- Per mode: DC and offset removal, a low-pass matched to the Gaussian pulse, a free-running Gardner timing loop
  (symbols timed before any sync), level tracking from the preamble, and a 2- or 4-level slicer into the existing
  framer and IL2P paths. Carrier detect from loop lock and eye opening; skip the FD6818's 25 ms reads while it holds,
  as patch 0043 does on transmit.

## Risks

PHASE_OUT may be a slow peak meter; the FD6818's audio may be band-limited; changing CLK_MGR may upset FM receive,
DTMF or CTCSS timing; modem register reads at 38 kHz may stall the bus; PHASE_OUT saturates with the AF gain setting
(on another HR_C7000 board it read exactly 32 × the RF_MODE gain field).

Effort: tooling 0.5-1 day, experiments 1-2 days to the decision point, then 2-3 days for the provider and switch,
3-5 days for the per-mode receiver with host tests, 2 days on air.
