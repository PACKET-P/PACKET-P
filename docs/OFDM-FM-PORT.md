# OFDM-FM (pdn-soundmodem's ofdm-fm-6k-fast) in fixed point

`src/pkt/pkt_ofdm.c`, `pkt_ofdm_dsp.c` (+ `.h`, and `pkt_ofdm_tables.h` from `tools/gen_ofdm_tables.py`): a C11,
fixed-point, malloc-free port of pdn-soundmodem's OFDM-FM burst format for the DM-32's CK803S, with transmit (frame
-> 24 kHz int16) and receive (24 kHz int16 -> frames). It interoperates with pdn-soundmodem both ways. Not yet
wired into RadioFoundry (no patch); nothing has been on a radio.

**On the radio (patch 0056, 2026-12-08):** mode 15, "OFDM6K". Receive: the 24 kHz tap (wide data receive); the
radio task copies samples into a 16384-sample ring and a worker task (priority 2, below the radio, input and host
tasks) runs `pkt_ofdm_rx`. Transmit: the job's frames rendered at the key-up into int8 samples (pdn's full scale at
about 3.15 kHz of deviation) and played by the soft modulator's sample player (`hal_afsk_t.pcm8_start`, 40 kHz
ticks, linear interpolation). State in the parked codec's RAM window (`hal_system_t.scratch`, 83 KB; receive and
transmit share it; the RAM-monitor entry revokes it). Carrier sense: the discriminator's quieting in 10 ms blocks
(the lead-in silence has no OFDM to sync on). Listening costs about 8 % of the CPU. Radio to radio, one radio on a
dummy load: one way 11/11 each direction; connected mode 10/10 round trips with 40- and 200-byte messages, about one
link retry per round trip (open), decision SNR about 22 dB. Not yet against pdn-soundmodem on air.

Status 2026-12-08: host tests pass; interop with pdn-soundmodem (the build VM's copy of `ref/pdn-soundmodem`) is
70/70 frames each way clean and through impairments; CK803 cost measured in XuanTie QEMU.

## API

```c
pkt_ofdm_tx_t tx;	// 7.7 KB
pkt_ofdm_tx_start(&tx, PKT_OFDM_6K_FAST, frame, n, amp, lead_in);	// AX.25 frame without FCS, <= 400 bytes
while ((k = pkt_ofdm_tx_pcm(&tx, buf, max)) > 0) { ... }	// 24 kHz samples, one symbol (1056) rendered at a time

pkt_ofdm_rx_t rx;	// 35 KB (PKT_OFDM_RX_SYMS 4)
pkt_ofdm_rx_init(&rx, frame_cb, ctx);
pkt_ofdm_rx(&rx, samples, n);	// any block size; frame_cb(ax25, len, ctx) per good frame; rx.st = counters
pkt_ofdm_rx_busy(&rx);	// DCD: on a sync plateau or inside a burst
```

`amp` is the int16 count for pdn's float full scale (its reference symbols peak at 0.7; 26000 leaves headroom).
`lead_in` silent symbols (44 ms each) go first: pdn sends ceil(TXDELAY / 44 ms), at least one, before the first
frame of a keyup and none before the others ("contiguous bursts"). Modes: `PKT_OFDM_6K_FAST` (the target),
`PKT_OFDM_6K` (QPSK 1/2) and `PKT_OFDM_NARROW` (geometry 0, QPSK 1/2) transmit; receive takes whatever a header
names that fits (below).

**24 kHz is enough both ways.** pdn runs a 2048-point transform at 48 kHz; at 24 kHz a 1024-point transform has
the same 23.4375 Hz bins and the same carriers, and the signal (nothing above 6 kHz) is exactly pdn's 48 kHz
waveform taken every other sample (cyclic prefix 64 -> 32). Our 24 kHz output, interpolated to 48 kHz by any
decent resampler, is what pdn decodes; pdn's 48 kHz bursts decimated to 24 kHz are what we decode.

## The wire format as implemented

From `OfdmFmBurstCodec.cs` (pdn) and M0LTE.Fec 0.3.0 (its FEC package; source at github.com/M0LTE/M0LTE.Fec
1b166fe, read on the VM). All at 24 kHz: N = 1024, CP = 32, a symbol 1056 samples (44 ms), carriers from bin 9.

- Geometry 0 (acquisition, "Narrow"): 116 carriers, bins 9..124, pilots at positions 14, 44, 72, 102.
  Geometry 1 (the 6 kHz span): 248 carriers, bins 9..256, pilots at 16, 46, 78, 108, 140, 170, 202, 232
  (Math.Round half to even of (p + 0.5) x total / pilots). Geometry 2 (8 kHz) exists in pdn's table; we skip it.
- Reference pattern: carrier c is +1 or -1 by .NET `new Random(20260808).Next(2)` (Knuth's subtractive generator,
  reproduced in the table generator and checked against dotnet), the same prefix for every geometry.
- Burst: lead-in silence; **sync** (geometry 0, even absolute bins only, ref x sqrt 2, so its halves repeat);
  **reference** (geometry 0, the pattern); **header** (one symbol, geometry 0); **payload reference** (geometry 1
  only); **payload** symbols. Each symbol's prefix is its last 32 samples.
- Header: 52 bits MSB first: geometry 4, constellation bits 4, coding id 4, length 12, recommendation (geometry 4,
  constellation 4, coding 4; we send zeros = none), CRC-16/X.25 over the first 5 bytes (the low nibble of byte 4
  zero) 16. K=9 (0o561/0o753) rate 1/2 tail-biting -> 104 bits, golden-prime interleaved (stride 67), then data
  carrier d of the header symbol carries interleaved bit (d x 51) mod 104 (112 carriers, so 8 bits go twice), BPSK
  (bit 1 = +1), pilots = reference.
- Payload: frame + CRC-16/X.25 (low byte first), scrambled (9-bit LFSR, taps 9 and 5, seed 0x1FF, MSB of each byte
  first), K=7 (0o133/0o171) tail-biting rate 1/2 punctured to 2/3 (A 11, B 10), golden-prime interleaved over the
  coded length n (stride = next prime after floor(n / 1.62) **as IEEE double division**: 50n/81 except at some
  multiples of 81 where the double rounds down; a 18-entry table reproduces it, checked to n = 140000), then 6 bits a
  data carrier MSB first onto Gray QAM-64 (high 3 bits I, low 3 Q, levels (2l - 7) / sqrt 42); pilots = reference;
  the last symbol padded with pdn's hashed pad bits. Coding ids: 0 none, 1-3 K=7 1/2 2/3 3/4, 4-6 K=9, 7 LDPC,
  8-9 K=7 5/6 7/8.
- Levels: each layout scaled by pdn's drive (0.7 / peak of its unclipped reference symbol); every symbol clipped to
  a crest-factor limit (10 dB for QAM-64 symbols and the references, 5 dB for the header) and filtered back to its
  band, three passes, then each carrier's clipping error bounded to 0.3 x the minimum distance (header and
  payload), as pdn does.

## Receiver

1. DC blocker (~15 Hz), 2048-sample ring.
2. Sync: Schmidl-Cox on the two halves (running sums, 15-bit mantissas, every 4th start while hunting), threshold
   0.8; on a hit the metric is kept until it falls under 0.7; the window is the middle of the stretch within 3 % of
   the peak, then corrected from the reference symbol's phase ramp to sit 16 samples (half the prefix) into it.
   A sync symbol whose odd-bin power is not under half its even-bin power is rejected (tones, decay tails).
3. Noise power per bin from the sync symbol's empty bins; channel estimate from each reference symbol, denoised by
   pdn's delay-domain Wiener filter.
4. Header: equalised, the pilots' common phase removed, soft bits weighted by channel power, summed over repeated
   slots, scaled to a mean magnitude, K=9 Viterbi, CRC and field checks as pdn.
5. Payload symbols are transformed as they arrive and kept (248 carriers x int16, scaled to the channel). At the
   last one: per-symbol timing (decision-directed phase-vs-bin fit, pdn's MeasureDelay, three widening passes,
   predicted from the previous symbols' rate) corrects the sample-clock drift as a phase ramp; the channel is
   refined from the burst's decisions (pdn's RefineChannel, +-4 taper); carrier weights from the decisions' error
   (pdn's NoiseWeights: median over +-8 carriers, spur rule, 0.01..100); max-log soft bits (per axis, Gray),
   deinterleave, depuncture, K=7 Viterbi; descramble and CRC. If the CRC fails: again with power weights, then
   with the reference channel alone (pdn tries several readings too).

Receive holds what a header names if it fits: geometry 0 or 1, BPSK/QPSK/QAM-16..256 (not 8-PSK), any
convolutional coding (not LDPC), frame <= `PKT_OFDM_MAX_PAYLOAD` (400 = `PKT_AX25_MAX`), payload <=
`PKT_OFDM_RX_SYMS` symbols (4: 478 bytes at 6k-fast, 118 at QPSK 1/2). Anything else is counted in `st.skipped`
and jumped over by its length.

## What is simplified against pdn

- **Timing** is tracked as a per-symbol phase ramp in the frequency domain, not by resampling the audio along a
  delay curve (pdn's ClockTracked / ResampleAlong / sub-symbol knots). Within a symbol the drift is < 0.03 samples
  at 20 ppm, so the ramp is equivalent; the window never moves (a 4095-byte burst drifts < 1 sample at 20 ppm,
  well inside the 16-sample margin).
- Not done: pdn's "searched" header read (zero-forced, delay search: for gross timing errors; our window is set
  from the reference's ramp), decode-feedback polishing, the saturation guard in the noise weights, the sync search
  band-limit filter (pdn low-passes the search copy to the acquisition band; we search the raw copy, which costs a
  little sync margin at low SNR but QAM-64 needs ~16 dB anyway), retrying a failed sync at other plateau positions.
- Not implemented: follow-on frames (`ofdm-fm-8k-follow`: header-only bursts inside a keyup), the adaptive-rate
  recommendation (we send none and ignore what we hear), LDPC, 8-PSK, geometry 2, transmitting more than one mode
  at a time. None is used by ofdm-fm-6k-fast.
- Integer arithmetic throughout (no float, no libm); tables are generated offline. The Viterbi uses a 160-step
  windowed traceback (depth 96) instead of pdn's whole-block one.

## Interop and tests

`make -C tests ofdm` (also in `make test`) and `tools/vm.sh 'tools/ofdm_interop.sh'` (build VM: .NET 10, pdn at
/root/pdn/pdn-soundmodem). Results 2026-12-08:

Our TX -> our RX (`tests/test_ofdm.c`, channel = band-limited resampling for the clock error, 2-pole 6 kHz
Butterworth, noise against the bursts' power over the 24 kHz band):

| channel | frames |
|---|---|
| clean | 20/20 |
| gain -0.3 (inverted), DC +800, +20 ppm, 30 dB, 6 kHz roll-off | 20/20 |
| gain 1.8, DC -300, -20 ppm, 27 dB, roll-off | 20/20 |
| FM-shaped (6 dB/octave) noise 27 dB, +15 ppm, roll-off | 20/20 |
| 7 keyups of 3 contiguous bursts, +20 ppm, 30 dB | 21/21 |
| gain 0.05 (weak level), 30 dB | 10/10 |
| white noise 12 / 14 / 16 / 18 / 20 dB, +20 ppm, roll-off | 4 / 14 / 20 / 20 / 20 of 20 |
| ofdm-fm-6k (QPSK 1/2) 14 dB | 10/10 |

pdn -> us (pdn's renders at 48 kHz, `tools/ofdm_chan.py` to 24 kHz with impairments, our decoder):

| source / channel | frames |
|---|---|
| pdn Samples tool (10 frames, 26..216 bytes): clean; gain -0.4 + DC 500; +20 ppm roll-off 30 dB; -20 ppm 25 dB; +20 ppm 20 dB | 10/10 each |
| `tools/ofdm_pdn.fsx` (pdn's modem driven directly): 60 random frames 16..400 bytes, keyups of 3 contiguous bursts: clean; +20 ppm roll-off 25 dB; -20 ppm 22 dB gain -0.5 | 60/60 each |

us -> pdn (our 24 kHz renders, impaired at 24 kHz, interpolated to 48 kHz):

| source / channel | frames |
|---|---|
| the Samples tool's 10 frames, pdn's MultiDecode: clean; +20 ppm 30 dB; -20 ppm 25 dB; +20 ppm 20 dB | 10/10 each |
| the same 60 random frames, pdn's modem (fsx): clean; +20 ppm 25 dB; -20 ppm 22 dB | 60/60 each |

Same impaired audio (pdn's 60 frames, +20 ppm, roll-off), our receiver at 24 kHz vs pdn's at 48 kHz:
12 dB 9 vs 9, 14 dB 40 vs 44, 16 dB 59 vs 60, 18 dB 60 vs 60: about half a decibel behind pdn at the threshold.

## CPU and RAM on the CK803

`tools/vm.sh 'tests/csky/ofdm_bench.sh'`: `tests/csky/ofdm_bench.c` built with RadioFoundry's compiler image,
instruction counts from XuanTie QEMU's insn plugin (QEMU built on the VM at /root/xqemu: XUANTIE-RV/qemu 3287d345 +
csky-rust-buildroot patches 0001-0004 + `research/csky/qemu-ck803dsp.patch`). The bench sends a 400-byte and a
100-byte 6k-fast frame into 1.5 s of noise (~30 dB) and receives it; both decode on the CK803.

| | ck803s -Os (RadioFoundry's flags) | ck803s -O2 | ck803se -O2 (DSP) |
|---|---|---|---|
| receive, sync search only (no signal) | 3.4 M instr/s | 3.2 M/s | 3.0 M/s |
| receive, per 6k-fast burst on top (both frames' average) | 10.9 M | 9.8 M | 9.0 M |
| receive, the bench's 1.5 s with 2 bursts | 17.8 M/s | 16.3 M/s | 14.9 M/s |
| transmit, per symbol (44 ms of audio) | 1.03 M | 0.93 M | 0.84 M |
| code (both files + bench) | 23.0 KB | 26.7 KB | 27.3 KB |

Worst case receive, back-to-back 400-byte bursts (8 symbols, 0.35 s each): ~3.4 M/s + 10.9 M / 0.35 s ≈ 35 M
instructions per second of audio, under 20 % of 192 MHz at one instruction a cycle (flash wait states and the 4 KB
I-cache will cost more; not measured). Idle hunting is ~2 %. Transmit rendered as it plays costs 1 M a symbol =
23 M/s (~12 %), or render ahead. Where receive goes (ck803s -Os): FFT 29 %, channel denoiser 17 %, Viterbi 14 %,
the per-sample search 11 %, 64-bit multiply helper 7 %.

Most of a burst's cost lands at its end (tracking, refinement, Viterbi: ~8-9 M instructions, ~50 ms): call
`pkt_ofdm_rx` from a task that can lag by that much, with ~2000 samples of input buffering, or feed it after the
carrier drops (capture then decode works unchanged: the decoder only needs the samples in order).

RAM (all in the caller's structs, no heap; sizes on the CK803 = host):

| part | bytes |
|---|---|
| `pkt_ofdm_rx_t` total | 35 144 |
| input ring (2048 x int16) | 4 096 |
| sync plateau record | 768 |
| channel estimates (116 + 248 complex int32) | 2 912 |
| payload bins (4 symbols x 248 x 2 x int16) | 3 968 |
| soft bits (4 x 1440 int8) | 5 760 |
| FFT / per-carrier scratch (1024 int32) | 4 096 |
| decoding: channel, inverse, weights | 4 464 |
| Viterbi (metrics 2 KB, 160-step decision ring sized for K=9 5 KB, output table) | 7 680 |
| header soft bits, frame buffer, misc | ~1 400 |
| `pkt_ofdm_tx_t` | 7 664 |

Each extra receive symbol (`PKT_OFDM_RX_SYMS`) costs 2 432 bytes. Transmit and receive can share memory on a
half-duplex radio (a union), and both fit the reclaimed 0x43a00-0x58000 window with ~40 KB to spare. Stack use is
not measured; the locals are small (the largest a 17-entry median window).

## Open issues

- Not integrated: no RadioFoundry patch, KISS/SETHW mode number, or channel setting yet; nothing on a radio. The
  radio's FM receive copy, deviation and the TX audio path's flatness above 3 kHz (the FD6818 path is a voice
  path: docs/GFSK-ON-THE-RADIO.md) decide whether 6k-fast is usable at all; ofdm-fm-narrow (geometry 0) is the
  fallback and is supported.
- CPU headroom left on the table: radix-4 FFT, the denoiser (O(n^2): an FFT-based or fewer-tap version), and the
  Viterbi decision ring sized for K=9 (5 KB) when only the header needs K=9 (could reuse the bins area).
- Weak-signal gap to pdn (~0.5 dB at 14 dB): pdn's resampled timing track, decode feedback and search band-limit
  are not done.
- Follow-on frames and the rate recommendation are not implemented (pdn's 8k-follow / adaptive modes).
- The test channel's noise is white or first-difference shaped; the radio's real discriminator noise and audio
  filters are untested.

## Files

`src/pkt/pkt_ofdm.[ch]`, `pkt_ofdm_dsp.[ch]`, `pkt_ofdm_tables.h`; `tools/gen_ofdm_tables.py` (tables),
`tools/ofdm_interop.sh`, `tools/ofdm_chan.py`, `tools/ofdm_pdn.fsx` (interop, on the VM); `tests/test_ofdm.c`
(host test and `--render`/`--decode`/`--render-random`/`--check` tools), `tests/csky/` (CK803 bench). Borrowed
functions are listed in docs/BORROWED.md.
