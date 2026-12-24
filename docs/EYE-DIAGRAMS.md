<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Eye diagrams

One figure per packet mode and radio, as a DM-32UV and a DM-36 transmit it: the eye diagram, the FM levels at the
symbol instants and the RF spectrum.

| Mode | NinoTNC mode | DM-32UV | DM-36 | The eye |
|---|---|---|---|---|
| 9600CI | 3 | [figure](screens/eye_9600CI.png) | [figure](screens/eye_dm36_9600CI.png) | C4FSK, 4800 baud: 4 levels |
| 19200CI | 1 | [figure](screens/eye_19200CI.png) | [figure](screens/eye_dm36_19200CI.png) | C4FSK, 9600 baud: 4 levels |
| 9600G | 0 | [figure](screens/eye_9600G.png) | [figure](screens/eye_dm36_9600G.png) | GFSK 9600 baud, AX.25 G3RUH: 2 levels |
| 9600GI | 2 | [figure](screens/eye_9600GI.png) | [figure](screens/eye_dm36_9600GI.png) | GFSK 9600 baud, BT 0.5, ±3 kHz: 2 levels |
| 4800GI | 4 | [figure](screens/eye_4800GI.png) | [figure](screens/eye_dm36_4800GI.png) | GFSK 4800 baud, BT 0.5, ±1.2 kHz: 2 levels |
| 3600QI | 5 | [figure](screens/eye_3600QI.png) | [figure](screens/eye_dm36_3600QI.png) | QPSK, 1800 baud on a 1650 Hz audio carrier: I after the RRC matched filter |
| 1200A | 6 | [figure](screens/eye_1200A.png) | [figure](screens/eye_dm36_1200A.png) | AFSK 1200 baud, AX.25: the audio tone's frequency |
| 1200AI | 7 | [figure](screens/eye_1200AI.png) | [figure](screens/eye_dm36_1200AI.png) | AFSK 1200 baud, IL2Pc: the same |

## How they were made

- **Transmitters:** a DM-32UV and a DM-36 on build cf8f2ce (patches 0160 to 0167), 5 W into dummy loads on 438.800 MHz.
  40 UI frames of 128 bytes per mode through KISS, 300 ms TXDELAY.
- **Receiver:** an RTL-SDR tuned 100 kHz above the signal at 1.024 MS/s, gain 49.6, on 2026-12-24. One recording per
  mode (`tools/txspectrum/capture.py --short 0 --long 41 --aprs-power 4`), the bursts about 27 to 30 dB above the noise.
- **Processing:** `EYE_BURSTS=40 EYE_WINDOW_S=300 tools/eye_plots.py modeN.u8 "[(N, 0.0)]" OUTDIR`. It demodulates FM
  in software (numpy only). The eye and the levels come from the frame after the preamble, without the first 40 ms
  after key-up or the unmodulated carrier before unkey. The 9600G preamble is scrambled flags, which look like data, so
  there the whole burst is used. The script's docstring has the details.

| Mode | Ideal | Radio | At the symbol instants | Peak deviation | Eye opening | 99% bandwidth |
|---|---|---|---|---|---|---|
| 9600CI | ±2465 Hz | DM-32UV | ±2463 Hz | 2694 Hz | 59.7 (19.6) | 7.8 kHz |
| | | DM-36 | ±2489 Hz | 2729 Hz | 70.6 (22.1) | 7.8 kHz |
| 19200CI | ±4886 Hz | DM-32UV | ±4838 Hz | 5362 Hz | 40.0 (13.7) | 15.2 kHz |
| | | DM-36 | ±4937 Hz | 5512 Hz | 45.4 (15.1) | 15.8 kHz |
| 9600G | ±2793 Hz | DM-32UV | ±2798 Hz | 3322 Hz | 20.1 | 10.2 kHz |
| | | DM-36 | ±2810 Hz | 3323 Hz | 20.1 | 10.2 kHz |
| 9600GI | ±2793 Hz | DM-32UV | ±2796 Hz | 3316 Hz | 20.4 | 10.2 kHz |
| | | DM-36 | ±2815 Hz | 3340 Hz | 19.6 | 10.5 kHz |
| 4800GI | ±1125 Hz | DM-32UV | ±1125 Hz | 1327 Hz | 22.2 | 5.2 kHz |
| | | DM-36 | ±1127 Hz | 1327 Hz | 23.1 | 5.0 kHz |
| 3600QI | - | DM-32UV | EVM 13% | 2556 Hz | 7.4 | 7.2 kHz |
| | | DM-36 | EVM 13% | 2583 Hz | 7.5 | 7.2 kHz |
| 1200A | 1200 / 2200 Hz | DM-32UV | 1154 / 2230 Hz | 2647 Hz | 12.9 | 8.8 kHz |
| | | DM-36 | 1156 / 2230 Hz | 2668 Hz | 13.1 | 8.8 kHz |
| 1200AI | 1200 / 2200 Hz | DM-32UV | 1161 / 2226 Hz | 2642 Hz | 13.4 | 8.8 kHz |
| | | DM-36 | 1161 / 2227 Hz | 2666 Hz | 13.3 | 8.8 kHz |

- **Ideal:** what an exact signal reads through the same measurement, which rounds the peaks off a little. For the AFSK
  modes it is the two tones.
- **Eye opening:** the separation of the outer levels divided by the sum of their spreads (standard deviations).
  Bigger is better. For the 4-level modes the worst pair of neighboring levels is in brackets. For QPSK it uses the I
  and Q clusters.
- Eye openings are comparable between modes of the same kind, not across kinds: a 2-level and a 4-level eye are
  measured differently, and the AFSK and QPSK eyes come from audio, not straight from the FM discriminator.

## 2 m

The two modulators together reach about ±2.5 to 2.8 kHz on 2 m, so 19200CI has about half its deviation there and
9600G/9600GI 85 to 95%. The other modes are within about 3% of 70 cm.

## Earlier measurements

The figures and numbers of builds p73 and p79 (2026-12-09) are in this file's history. They were made before the
deviation followed the radio's factory calibration: 9600CI read ±2648 Hz, 9600GI ±2930 Hz and 19200CI ±3411 Hz.
