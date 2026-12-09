<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# A direct receive path: plan and findings

Status: first experiments run 2026-12-07 (results below): a faster FM receive copy works, and the receive chain is
flat to about 6 kHz. The transmit side bypasses the HR_C7000's packaged processing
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

## Results (2026-12-07)

Tools: `DL_CHIP_SOC_SAMPLE` (patch 0047, bench build: one register read at a fixed rate with interrupts off), and the
live demodulator-input capture with a one-shot mode (`d.cap_arm(once=True)`, patch 0048, `CONFIG_AIR_RAW=y` images:
4,096 samples of what the soft modem gets). Signal: the hat's test pattern in its 9600-baud GFSK mode (a 1,200 Hz
square at ±3 kHz, odd harmonics at 3.6, 6.0, 8.4 kHz), with the RTL-SDR's demodulated capture as the reference for
what the hat sent. The radio sat in its normal 9600CI receive set-up.

- **E1, PHASE_OUT: ruled out as a sample source.** It reads ±32 × the AF gain field whatever the signal (1216 at
  0x26; 512, 256 and 2048 at gains 0x10, 0x08 and 0x40), the same word in every one of 1,024 reads at 25 µs, and it
  holds its largest value (2048 stayed after the gain went back to 0x26): a peak-hold of the clipped AF input that
  never resets in this set-up. The status block 0x1C0-0x1FC reads 0x00012001 then zeros.
- **E3, a faster copy: works.** CLK_MGR 0x1C is 0x2E002900 (defaults: 32 kHz numerator 0x600 and 192 kHz 0x100 over
  denominators of 5, apparently from 49.152 MHz). Halving the 32 kHz numerator (0x2B002900) doubled the copy from
  8,000 to 16,000 samples/s exactly, with no overruns or copy restarts; 0x200 gave 24,000 and 0x180 32,000. Putting
  the register back restored 8,000. The radio stayed up throughout. Side effects on other blocks clocked from the
  32 kHz divider (FM playback, CTCSS/DTMF decode, anything timed by it) are not yet checked.
- **E2, the chain's bandwidth: flat to about 6 kHz.** Response at each harmonic, radio copy against the SDR,
  normalised at 1.2 kHz:

  | Copy rate | 3.6 kHz | 6.0 kHz | 8.4 kHz |
  |---|---|---|---|
  | 8 kHz (today) | −16.2 dB | (above Nyquist) | |
  | 16 kHz | −0.4 dB | −7.4 dB | |
  | 24 kHz | +0.5 dB | −1.4 dB | −8.5 dB |
  | 32 kHz | −0.9 dB | −2.4 dB | −6.9 dB |

  The copy's own decimation filter scales with its rate; the FD6818 and the HR_C7000's AF input stay within about
  2 dB to 6 kHz and are 7-8 dB down at 8.4 kHz. **Enough audio bandwidth for 9600-baud 2FSK.** The copy also showed
  even harmonics (2.4, 4.8, 7.2 kHz) the SDR didn't: some distortion in the chain at ±3 kHz deviation, possibly the
  AF input clipping; not yet looked into.

![Receive chain response by copy rate](screens/rx_chain_bandwidth.png)

**So the plan changes:** candidate B (a faster copy) replaces candidate A. The design keeps today's copy path and
its interrupt, at a higher rate (24 or 32 kHz, or 38.4 kHz with numerator 0x140 if that works), with receivers that
know the rate. E4 (the status block) and E5 (the MCU ADC) no longer matter.

**Next steps:**
1. Check what else the 32 kHz divider clocks (FM receive audio, CTCSS, DTMF, timers) and limit the faster copy to
   the packet receive session.
2. Measure the soft modem's and the GFSK demodulator's CPU at the higher rates (they expect 8 kHz today and would
   need their rate set).
3. ~~Look into the even-harmonic distortion~~: the FD6818's narrow-band mode, see the 2026-12-08 results.
4. Then the receiver design below, and a 9600-baud GFSK receiver (NinoTNC modes 0 and 2) as the new capability.

## Results (2026-12-08): the distortion and the 0x43 filter

Signal: the hat's C4FSK test pattern (mode 3: +3 +3 -3 -3 through its pulse filter, close to a 1,200 Hz sine; harmonics
-58 dB or lower on the SDR), the radio copy at 24 kHz, one setting changed at a time (bench image with the raw
capture, patch 0050).

- **The even-harmonic distortion is the FD6818's narrow-band mode.** In the packet receive set-up (0x43 = 0x4048, the
  DMR word, whatever the channel's bandwidth) the copy runs flat into about +-16,600 counts at gain 0x26 from about
  2.4 kHz real deviation: H2 -26 dB, H3 -17 dB at the hat's default CDEV4 2500 (about +-3 kHz), against -56/-49 dB at
  CDEV4 1000. So today 9600CI's outer symbols are squashed (the framer's level tracking hides it).
  - Not it: the HR_C7000 AF gain (RF_MODE b23:16, 0x08-0x40 scales the copy 3,500-28,000 counts, distortion
    unchanged), the HR_C7000 receive bias (SIG_CENTER b15:0), the guide's demodulator gain (0x44 [12:11]) and DAC
    level (0x23 [3:0]) (no effect on the DM-32), the filter step without the wide bit (0x7048).
  - **It: the wide-band bit, 0x43 bit 5.** 0x4068 or 0x3068: H2/H3 -60/-54 to -60 dB. The bit halves the
    demodulator's output (10,700 to 5,767 counts at CDEV4 1000). 0x3068 is the narrowest clean step (0x2068 starts to
    cut, H3 -43 dB; 0x1068 H3 -25 dB).
  - **Wide needs the AF gain doubled.** 0x3068 at gain 0x26 decodes nothing (0/20 at -72 dBm, not even a sync): the
    soft modem's sync search expects the level. With 0x40 or 0x4C it decodes as before.
- **Weak signals: wide wins.** Frames decoded (the node's NODES broadcasts through the hat, 9600CI, radio receive
  only):

  | Set-up | Signal | 0x4048 (today) | 0x4848 (weak filter = normal) | 0x3068, gain 0x4C | 0x3068, gain 0x40 |
  |---|---|---|---|---|---|
  | Radio without antenna (floor -128 dBm, thermal) | -110 dBm | 0/5 | | 5/5 | |
  | | -107 dBm | 0/5 | | 5/5 | |
  | | -103 dBm | 5/5 | | 5/5 | |
  | Small antenna (floor -83 dBm, local broadband noise) | about -78 | 0/10 | 0/10 | 0/10 | 0/10 |
  | | about -73 | 0/10 | 0/10 | 0/10 | 7/10 |
  | | about -70 and up | 10/10 | 10/10 | 10/10 | 10/10 |

  In thermal noise the wide set-up decodes at least 7 dB lower (few frames: to be repeated with a finer sweep); in
  strong local noise the four are within a couple of dB. **The weak-signal filter field (0x43 [11:9]) made no
  difference** (0x4848 against 0x4048).
- **Done as patch 0051** (below) for 9600CI; 4800GI stays narrow. The thermal-noise sweep with more frames is still to
  repeat.

## Built (2026-12-08)

- **Patch 0051, the wide receive for 9600CI** (`CONFIG_PKT_RX_WIDE`, on by default; `=n` is the old narrow set-up).
  The packet session asks the board for a wide data receive (`hal_radio_t.rx` with `RADIO_BW_25K` in the DMR set-up;
  every real DMR receive passes 12.5 kHz). The DM-32 then writes FD6818 0x43 = 0x3068 (`fd6818_variant_t.bw_data_wide`)
  and the HR_C7000 AF gain 0x4C (`hrc7000_set_af_gain`); every other receive puts 0x4048 / 0x26 back. On the radio:
  0x43 reads 0x3068 in the session, and the node's frames decode 10/10 at hat power 4, where 0x4048 got 0/10.
  4800GI stays narrow (its +-1.2 kHz doesn't reach the clip). Host tests: `aprsRadioTestPkt` (wide) and
  `aprsRadioTestPktNarrow` (switch off).
- **Patch 0052, 9600 GFSK IL2Pc (NinoTNC mode 2; pdn-soundmodem's fsk9600-il2p; "9600GI" on the radio)**, framed as
  mode 4. Not G3RUH: that is mode 0, 9600 GFSK AX.25 (TODO 10):
  - Receive: the tap at 24 kHz (`hal_baseband_t.rx_start_at`; the HR_C7000 driver sets CLK_MGR's 32 kHz numerator to
    0x200 for the tap and puts it back at the stop), on the wide receive, into `pkt_gfsk` at 9600 baud (x4 to 96 kHz,
    10 points a symbol, the 4800 receiver's design). 24 kHz rather than 32: the ring (two 256-sample halves) then holds
    21 ms against the radio task's 10 ms reads. pdn-soundmodem's mode 2 recording decodes 10/10
    (`tools/corpus_check.py`).
  - Transmit: always the software modulator keyed in FM (`c4_start` now takes the symbol rate: 9600, BT 0.5, 3 kHz,
    the hat's CDEV9 default); the chip's physical layer has no 9600 symbols/s.
  - SETHW 18 (until restart; a one-byte 2, saved, since patch 0067); the channel's mode list and APRS's modem list have
    it; the debug link's `modem_tmp` now overrides a PACKET channel's mode as SETHW does.
  - On air, hat (mode 2, `SET MODE 2` on the RP2350 node) to radio: 5/5, then 10/10 at each hat power 32, 8, 4, 2, 1.
    The first proof of the hat's mode 2 too.
  - Both ways, connected (the radio connecting to the RP2350 node, 2E0SIP-7): connect in 1 s, the welcome text, then
    10 node commands (`I`) answered 10/10, median 1.9 s, no link retries (13 frames from the radio, 12 from the node).
  - The radio's transmission on the SDR: +-3.1 kHz deviation (3.0 set, the Gaussian's overshoot), 99 % bandwidth
    9.7 kHz, 110 Hz low. Too wide for many 12.5 kHz band plans: a 25 kHz channel.
  - Not checked yet: what else runs off the 32 kHz divider while the tap runs fast (nothing else is active in a packet
    session, and the stop restores it), the receiver's CPU at 24 kHz, a weak-signal comparison with 9600CI.

## The receive bandwidth again, in the wide set-up (2026-12-08)

E2 was measured in the narrow set-up, before patch 0051. Re-run with the hat's mode 2 pattern (1.2 kHz square, +-3 kHz)
and a fresh SDR reference (good to 8.4 kHz; yesterday's for 10.8 kHz), radio copy against SDR at each odd harmonic:

| Set-up | 3.6 kHz | 6.0 kHz | 8.4 kHz | 10.8 kHz | even harmonics |
|---|---|---|---|---|---|
| wide 0x3068, 32 kHz copy | -0.4 | -3.1 | -6.0 | about -15 | -63 to -65 dB |
| wide 0x3068, 24 kHz copy | -1.4 | -3.4 | -10.1 | | -63 to -65 dB |
| 0x4068 / 0x7068, 32 kHz | -0.4 | -2.4 to -2.6 | -5.9 to -6.4 | about -13 to -15 | -62 to -65 dB |
| narrow 0x4048, 32 kHz | 0.0 | -1.9 | -6.8 | about -15 | -28 to -42 dB (the clip) |

The wide set-up removed the distortion but not the roll-off, which sits after the channel filter (the FD6818's audio
output or the HR_C7000's AF input): about -3 dB at 6 kHz and -6 dB at 8.4 kHz whatever the filter. 19.2K C4FSK (to
about 6.5 kHz) sees about -3.5 dB at its edge: use the 32 kHz copy. OFDM's 8 kHz presets lose about 6 dB on their top
carriers, a sensitivity cost, not a block.

## 19.2K C4FSK IL2Pc: the transmit response (2026-12-08)

A quick check of the software modulator's path for NinoTNC mode 1 (9600 symbols/s, needing audio to about 6.5 kHz):
FM keyed on the VFO at 500 mW, `soc_wave` sine tones on SIG_CENTER b23:16 at 20 steps (about +-520 Hz on the SDR),
the SDR measuring each tone's deviation. Flat: 0.0 dB at 1 kHz, -0.1 dB at 3.6 and 5.4 kHz, +0.2 dB at 6.0-7.2 kHz,
+0.4 dB at 8.4 kHz, +0.6 dB at 9.6 kHz (the register written at 141 kHz). The transmit side is no limit.

The catch is range, not response: the byte is 255 steps of 28.7 Hz and sits at 0x73, so about -3.3 / +4.0 kHz is all
it reaches. NinoTNC's mode 1 is 5.0 kHz outer (its simulator's gauss4fsk_19200.ini: inner 1667 Hz, BT 0.6).

Looked for more range (bench image, patch 0053 lets SIG_CENTER and RF_MOD_BIAS be written while keyed; 500 mW, SDR):

| Test | Result |
|---|---|
| b23:16 sine +-40 / 80 / 115 steps at base 0x73 | 1056 / 2128 / 3070 Hz: linear, 26.5 Hz a step (H2/H3 -31 to -45 dB) |
| +-127 at 0x73 (clips at 0) and at 0x80 (no clip in the byte) | 3251 / 3269 Hz, H3 -40 / -29 dB: the DAC's +-422 mV edge. Re-centring gains nothing |
| a +60 step held 400 ms | +1876 Hz throughout: DC coupled, the loop doesn't pull it back |
| RF_MOD_BIAS b15:8 (sig_reduce, the chip signal's MOD2 amplitude, 8.75-2240 mV) 0x10-0xFF while the chip's physical layer sends a constant +3 | +1840 Hz whatever the value: the chip takes it at key-up, so it is no fast DAC. With no chip signal (FM) it moves nothing either |

So about +-3.3 kHz is the software modulator's ceiling. Left: transmit mode 1 at about 66 % of NinoTNC's deviation
(about 3.5 dB less at a far receiver, which must set its 4FSK thresholds for it or track levels), or a two-path
modulator (the chip's 8 kHz FM audio for the low frequencies, the bias for the rest), which is speculative.

## OFDM-FM: the transmit test (2026-12-08)

Can the radio send pdn-soundmodem's OFDM-FM? pdn-soundmodem (on the build VM, .NET 10) rendered 10 `ofdm-fm-6k-fast`
bursts (211 Hz to 6 kHz, QAM-64 rate 2/3, about 22 kbit/s), each cut out, resampled to 25 kHz and quantised to signed
bias steps (pdn's full scale = 110 steps, about +-3 kHz; rms 23 steps). Converted back, the quantised samples decode
10/10, so 8 bits at 25 kHz lose nothing that matters. Patch 0054 (bench only) loads samples into the parked stock
codec's RAM window (83 KB) and plays them on SIG_CENTER b23:16 at a fixed rate with interrupts off.

On air (FM keyed on the VFO, 500 mW, 438.800, one keyup a burst): five bursts played on time (0.27 s, the latest
write 20 us late); the SDR's FM demodulation at 48 kHz into pdn-decode: **5/5, every IL2P CRC good**. With white
noise added to both the radio's received audio and the ideal quantised loopback, the two fall off together: 10/10 to
12 dB, 7 and 6 of 10 at 10 dB, 1 of 10 at 8 dB, none at 7 dB. The radio's transmit path costs nothing measurable at
QAM-64 2/3.

Not tested: the radio receiving OFDM (needs a second transmitter; the receive chain is flat to about 6 kHz at a
24-32 kHz copy), the 8 kHz presets (receive is 7-8 dB down at 8 kHz), and whether the CPU and RAM can run the modem
(the playback here is a bench tool, not a modem).

## If a candidate works: design sketch

- With the faster copy (B, the one that works) the existing half interrupt just comes more often: no new sampling
  interrupt. (The PHASE_OUT design, a 38.4 kHz timer reading it, is moot after E1.)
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
