<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# QPSK 3600 receiver: voice-band and flat FM audio

The QPSK 3600 receiver (`src/pkt/pkt_qpsk.c`) now decodes through a radio's voice path (pre-emphasis, de-emphasis,
the HR_C7000's FM band-pass) as well as through flat audio. Patch 0066's flat receive stays the default; the band-pass
being on no longer costs frames.

## The fault

With the HR_C7000's receive band-pass on, every frame carried one pattern-dependent bit error at the same place,
and a second error in the header lost the frame. A least-squares fit between `tests/qpsk/cap_bad.s16` (radio 2's
receive input, band-pass on) and our modulator's clean copy of the frame gives the two radios' end-to-end audio
response (`tests/qpsk/cap_bad_fir.h`, fit residual 28 dB). Its signature is a steep high pass near 400 Hz (large group
delay over the lower third of the signal, 480-1000 Hz) and a soft top: fitting Butterworth shapes to it, the best
by far is an eighth-order high pass at 400 Hz and a second-order low pass at 3.2 kHz, at each end. That model, noise
free, makes the same single RS fix on the captured frame as the radio did; 300 Hz/fourth-order shapes make none.
Offline, the eye through it is closed to -8..-11 dB MSE at the best sampling instant, while a 5-tap T/2 equalizer
opens it to -31..-33 dB.

## The bench: `tests/test_qpsk_channel.c`

Our modulator at 8 kHz, then a real FM link at 48 kHz complex baseband: the transmitter's audio path, FM at 2.5 kHz
peak deviation, white noise at a CNR in the receiver's 8 kHz IF (pdn-soundmodem's FM axis), the IF filter, a
discriminator, the receiver's audio path, back to 8 kHz. Between bursts the carrier is off (full discriminator noise).

- fm-data: flat both ends.
- fm-mic: 750 us pre-emphasis + the fitted band-pass on transmit, the band-pass + 750 us de-emphasis on receive.
- fm-meas: flat link, then the measured response (`cap_bad_fir.h`) as the receive audio path.

50 random APRS frames (40-230 bytes), one a burst, 100 ms preamble, per point. `make -C tests test` runs the quick
checks (the captures: cap_bad.s16 and radio 1's 30 SDR bursts; 20 dB on each channel); `make -C tests qpsk-sweep
WAVDIR=dir` prints the tables and writes each point's audio; `tools/qpsk_pdn.sh dir` runs pdn-soundmodem's
qpsk3600 (catalogue defaults) on the same WAVs. Diagnostic modes: `ber`, `mini`, `point`, `cal` (see `main`).

## Results (frames of 50)

| CNR dB | fm-data before | after | pdn | fm-mic before | after | pdn | fm-meas before | after | pdn |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 7 | 2 | 6 | 8 | 0 | 0 | 0 | 0 | 0 | 0 |
| 8 | 13 | 24 | 32 | 0 | 3 | 0 | 0 | 2 | 0 |
| 9 | 32 | 44 | 47 | 0 | 27 | 0 | 0 | 10 | 0 |
| 10 | 35 | 50 | 50 | 0 | 46 | 0 | 0 | 37 | 0 |
| 11 | 47 | 50 | 50 | 0 | 49 | 0 | 0 | 50 | 0 |
| 12 | 43 | 50 | 50 | 0 | 50 | 0 | 0 | 49 | 0 |
| 14 | 48 | 50 | 50 | 0 | 50 | 2 | 0 | 50 | 0 |
| 16 | 46 | 50 | 50 | 1 | 50 | 5 | 0 | 50 | 2 |
| 20 | 50 | 50 | 50 | 0 | 50 | 6 | 0 | 50 | 4 |
| clean | 50 | 50 | 46 | 1 | 50 | 8 | 0 | 50 | 3 |

At 12 dB (fm-data / fm-mic): before, after, pdn

| | before | after | pdn |
|---|---|---|---|
| audio carrier -50 Hz | 46 / 0 | 50 / 47 | 50 / 0 |
| -20 Hz | 45 / 0 | 50 / 50 | 50 / 0 |
| +20 Hz | 42 / 0 | 50 / 50 | 50 / 1 |
| +50 Hz | 41 / 0 | 50 / 43 | 50 / 2 |
| level x0.03 | 46 / 0 | 50 / 50 | 50 / 0 |
| level x3 (clipping) | 47 / 0 | 50 / 50 | 50 / 0 |
| preamble 30 ms | 42 / 0 | 42 / 11 | 50 / 0 |
| TX pre-emphasis, RX flat | 5 | 50 | 19 |
| TX flat, RX de-emphasis | 0 | 49 | 0 |

`cap_bad.s16`: before, the frame is lost (bad header); after, it decodes with no RS fix. Radio 1's SDR bursts: 30 of 30
before and after. pdn-soundmodem is ahead at the flat channel's knee (about 0.5 dB at 8 dB CNR) and with a 30 ms
preamble; through the voice path it decodes almost nothing.

## The design

Front end, matched filter at T and T/2 instants and Gardner timing are as before. Then:

1. **5-tap T/2 complex equalizer**, DD-LMS (step 2^-4 for a burst's first 64 symbols, then 2^-7), not adapting on the
   preamble's reversals (they show it two frequencies only; taught on them it decides data worse than untaught).
2. **Decisions kept 28 symbols late**: each symbol is decided again from the T/2 history through the taps as they are
   28 symbols on, so the sync word and header are decided with taps that have learnt the channel.
3. **Restart at the data**: when 28 data symbols are in, the taps restart at rest turned to the data's own angle
   (fourth power of the first symbols), from three starts (the instant, a quarter symbol either side), three LMS passes
   over those symbols each; the best fit is kept. Starting from rest, a constellation near 45 degrees or a timing
   instant between symbols made the taps learn wrongly.
4. **Coherent decisions** (quadrant change of the equalized symbol): the equalizer holds the phase.
5. **Carrier**: the preamble's reversals, against the symbol four back, give the audio carrier's offset when the data
   begins (a 2 Hz deadband, 8 Hz when the turns scatter: FM audio is on frequency); a slow decision-directed loop
   follows it on data.
6. **Timing** slow once the DCD holds (Gardner through the band-pass is mostly pattern noise); the timing loop's
   integrator made negligible (it was underdamped at the slow gain and walked off the eye).
7. **DCD** on the fourth-power coherence of the tentative turns (assert 0.5, release 0); a deframer reset when it
   falls, delayed by the lag.

What each bought (knee points, frames of 50: fm-data 8/9 dB, fm-mic 10/12/16, fm-meas 10/12/16, offsets at 12-14 dB,
total of 600; `MINI2=1 test_qpsk_channel mini 50` with the build switch shown):

| variant | d8 | d9 | m10 | m12 | m16 | x10 | x12 | x16 | offsets (4) | total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| old receiver | 19 | 30 | 0 | 0 | 0 | 0 | 0 | 0 | 87 | 136 |
| no equalizer (`EQ_TAPS=1`, differential) | 17 | 40 | 0 | 0 | 0 | 0 | 0 | 0 | 100 | 157 |
| no lag, no restart (`LAG=0`) | 31 | 38 | 11 | 18 | 22 | 7 | 16 | 20 | 134 | 297 |
| no restart passes (`EQ_PASSES=0`) | 33 | 46 | 32 | 40 | 45 | 29 | 37 | 38 | 182 | 482 |
| one start (`EQ_STARTS=1`) | 34 | 47 | 44 | 49 | 50 | 32 | 48 | 47 | 199 | 550 |
| differential decisions (`COHERENT=0`) | 20 | 43 | 36 | 49 | 50 | 21 | 47 | 49 | 199 | 514 |
| no carrier tracking | 37 | 47 | 48 | 49 | 50 | 36 | 49 | 50 | 0 | 366 |
| no DCD reset | 37 | 49 | 46 | 50 | 50 | 35 | 50 | 50 | 200 | 567 |
| timing slow only in a frame | 31 | 38 | 37 | 45 | 50 | 30 | 49 | 48 | 195 | 523 |
| LMS on the preamble too | 18 | 14 | 7 | 0 | 0 | 3 | 0 | 0 | 0 | 42 |
| 7 taps | 31 | 46 | 42 | 49 | 45 | 31 | 49 | 49 | 199 | 541 |
| **as built** | 37 | 48 | 49 | 48 | 50 | 37 | 50 | 50 | 199 | 568 |

The DCD reset made no measurable difference on this bench; it is kept as cheap insurance (pdn measured it matter).

Not done, measured: pdn-style timing diversity (three phases at -T/4, 0, +T/4, union of frames) would add 2-3 frames of
50 at the knees (about 0.2-0.3 dB) for three times the matched filters, equalizers and deframers (+1.5 KB RAM);
detector diversity (a second deframer on differential decisions) adds about 1. Neither is worth the RAM.

## Several frames in one key-up

pdn-soundmodem sends the first frame of a key-up after TXDELAY (300 ms) and each further frame after a 30 ms token
preamble (`SoundModemChannel.cs`, `item.Modulate(txDelay)` per frame). Each frame is modulated on its own: the carrier
and the differential phase start again from zero, the last symbol's pulse is cut a symbol after its centre, the level
is normalised per frame, and the pieces are written back to back. So within one carrier the next frame comes at a new
carrier phase and a slightly different instant, with 54 symbols of reversals to find them in. Our own transmitter
(`pkt_il2p_burst` from `take_il2p`) is one continuous stream with 4 bytes (16 symbols, 8.9 ms) of reversals between
frames: shorter than pdn's 30 ms and phase continuous, so it needs nothing longer.

The bench: `make -C tests qpsk-keyup NK=24 [WAVDIR=dir]` (`qpsk_sweep keyup`): key-ups of 4 random APRS
frames, carrier off between key-ups, frame 1 counted apart from frames 2-4. Sources:

- cont: our modulator, 300 ms of preamble, then 30 ms before each further frame, one continuous stream;
- pdnsim: pdn's way with our modulator (each frame modulated alone and butted on);
- ours: our transmitter's real burst (4-byte gaps).

`tools/qpsk_pdn_keyup.sh dir` runs pdn's decoder on the WAVs. (A fourth source, pdn-soundmodem's own audio rendered
by a C# tool linked against pdn's library, was removed on 2026-12-09: that library is AGPL and this repository is
MIT. The results below that used it stand.)

Before, the later frames of pdn's key-ups lost: the DCD holds through the 30 ms preamble, so the taps, held at the
last frame's carrier phase and instant, decided the next frame's sync word and header at the wrong angle; the restart
at the data only runs on a burst's first frame. Through fm-mic, even clean, 7 of 72 pdnsim frames were lost.

The change (`PKT_QPSK_WARM`, 24): a run of 24 reversals with the DCD up after a frame sets the receiver up again as for
a new burst (gain on the preamble, the restart at the data), with the taps the last frame left as a fourth start,
turned to the new frame's angle (fourth power of their own outputs) and scored untaught. They are kept unless a fresh
start fits the data's first symbols better by half; when they fit to -12 dB no fresh start is tried. Kept, they learn
slowly from there (the fast LMS of a new burst is not needed). Taps from noise are never a start: only after a sync.
Timing and carrier frequency carry on as they were. 24 reversals: our own 16-symbol gaps do not trigger it (a re-arm
there cost 5-7 frames of 72 at 9 dB through the voice path; continuous phase, nothing to find).

Frames 2-4 decoded, of 72 (24 key-ups a point; frame 1 of 24 in brackets, before / after):

| source | CNR | fm-data before | after | fm-mic before | after | fm-meas before | after |
|---|---:|---:|---:|---:|---:|---:|---:|
| pdn | 9 | 65 (24) | 68 (24) | 49 (17) | 51 (16) | 42 (13) | 31 (9) |
| pdn | 10 | 66 (24) | 71 (24) | 66 (20) | 67 (19) | 57 (20) | 64 (19) |
| pdn | 12 | 72 | 72 | 70 | 70 | 71 | 72 |
| pdn | 16 | 72 | 72 | 71 | 72 | 72 | 72 |
| pdn | clean | 72 | 72 | 72 | 72 | 72 | 72 |
| pdnsim | 9 | 59 (24) | 69 (23) | 45 (13) | 51 (15) | 36 (15) | 50 (16) |
| pdnsim | 10 | 64 | 72 | 50 (23) | 62 (22) | 43 (19) | 57 (17) |
| pdnsim | 12 | 69 | 72 | 62 | 72 | 66 | 72 |
| pdnsim | 16 | 71 | 72 | 61 | 72 | 64 | 72 |
| pdnsim | clean | 72 | 72 | 65 | 72 | 67 | 72 |
| cont | 9 | 69 (23) | 68 (23) | 54 (12) | 45 (12) | 40 (12) | 51 (18) |
| cont | 10 | 72 | 72 | 65 (21) | 66 (20) | 55 (16) | 66 (22) |
| cont | 12-clean | 72 | 72 | 71-72 | 71-72 | 72 | 72 |
| ours | 9 | 72 (23) | 72 (23) | 57 (16) | 63 (16) | 43 (11) | 44 (12) |
| ours | 10 | 72 | 72 | 69 (19) | 69 (19) | 61 (20) | 61 (20) |
| ours | 12-clean | 71-72 | 71-72 | 72 | 72 | 72 | 72 |

Frame 1 is 23 or 24 of 24 wherever not shown. At 9-10 dB (past the knee for fm-mic and fm-meas) a change anywhere in the
receiver moves single points by several frames either way (frame 1 itself moves by up to 4 of 24 at 9 dB), so read the
knee rows as noise of about +-5; the clear gains are pdnsim everywhere and pdn at 10 dB, and from 12 dB up no later
frame is lost on any source.

pdn-soundmodem's decoder on the same audio (frame 1 of 24 / frames 2-4 of 72): fm-data 9 dB 20/62 (pdn) 23/70
(pdnsim) 23/72 (ours) 22/71 (cont), 24/72 from 10 dB on every source; fm-mic and fm-meas 0 below 16 dB, 0-2 / 1-7 at
16 dB, 1-4 / 4-11 clean. It decodes its own later frames no worse than its first: the token preamble is enough for it,
and for us now.

The existing bench is unchanged: `MINI2=1 qpsk_sweep mini 50` 568 as before (d8 37, d9 48, m10 49, m12 48, m16 50,
x10 37, x12 50, x16 50, offsets 199); `make -C tests test` passes (cap_bad 1 frame, no RS fix; radio 1's SDR bursts
30 of 30; tests/caps). RF host tests aprsRadioTestPkt, aprsRadioTestPktDiag and aprsRadioTest pass on build/rf.

## Cost

- CPU (CK803S under QEMU's instruction plugin, `tests/csky/run_qpsk.sh`, pkt_qpsk at -O2): 866 instructions an 8 kHz
  sample on bursts, 845 on noise (with the key-up restart: 872 and 846; the bench's bursts are 400 samples apart, so
  the DCD often holds between them and each now gets the restart the old receiver skipped; `PKT_QPSK_WARM=0` measures
  868 / 846 in the same run) (6.9 M/s, about 18.6 % of 168 MHz at 4.5 cycles an instruction), against 546 / 541
  (11.7 %) before. Over the 15 % aim. The restart (three starts x three passes x 28 symbols) is a one-off burst of
  roughly 50k instructions when a burst's data begins.
- RAM: `pkt_qpsk_rx_t` 1192 bytes against 840 (+352: the T/2 history of 64 int16 pairs, 5 complex taps, state); the
  key-up restart's two fields fit in padding (1180 bytes on the CK803S either way).
- Image: FLASH 646036 B (71.7 %), RAM 202424 B (95.7 %) static; with the key-up restart (build/p68) FLASH 646596 B,
  RAM 202432 B.

## Next steps

- CPU: the matched filter (two 27-tap complex sums a symbol) is most of the cost; a polyphase table or a half-rate
  history would bring it back under 15 %.
- Short preambles through the voice path (30 ms: 11 of 50 on fm-mic): the restart needs 28 data symbols and the DCD
  to rise on the preamble.
- fm-data's knee is about 0.5 dB behind pdn-soundmodem (soft decisions into IL2P's RS, as pdn's erasures, would help).
- On air: receive with the band-pass on (`tools/qpsk_cap.py flat rx 0`) to confirm.
