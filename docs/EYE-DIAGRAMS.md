# Eye diagrams

One figure per packet mode, as a DM-32UV transmits it: the eye diagram, the FM levels at the symbol instants and
the RF spectrum.

| Figure | Mode |
|---|---|
| [eye_1200A.png](screens/eye_1200A.png) | AFSK 1200 baud, AX.25 (NinoTNC mode 6): eye of the audio tone frequency, RF deviation |
| [eye_1200AI.png](screens/eye_1200AI.png) | AFSK 1200 baud, IL2Pc (mode 7): the same |
| [eye_3600QI.png](screens/eye_3600QI.png) | QPSK 3600 bit/s, 1800 baud on a 1650 Hz audio carrier (mode 5): eye of I after the RRC matched filter, I and Q at the symbol instants |
| [eye_4800GI.png](screens/eye_4800GI.png) | GFSK 4800 baud, BT 0.5, ±1.2 kHz (mode 4): 2-level eye |
| [eye_9600CI.png](screens/eye_9600CI.png) | C4FSK 9600 bit/s, 4800 baud (mode 3): 4-level eye |
| [eye_9600GI.png](screens/eye_9600GI.png) | GFSK 9600 baud, BT 0.5, ±3 kHz, IL2Pc (mode 2): 2-level eye |
| [eye_19200CI.png](screens/eye_19200CI.png) | C4FSK 19200 bit/s, 9600 baud (mode 1): 4-level eye |
| [eye_9600G.png](screens/eye_9600G.png) | GFSK 9600 baud, AX.25 G3RUH (mode 0): 2-level eye |

## How they were made

- **Transmitter:** DM-32UV radio 1, build p73 (commit 8f987f1: patch 0069 keeps the RTOS tick in RAM), 500 mW on 438.800 MHz, its antenna
  a few metres from the receiver. Each mode sent 4 AX.25 connect attempts (SABM) with a 300 ms TXDELAY, driven over
  the debug link.
- **Receiver:** an RTL-SDR tuned 100 kHz above the signal, recorded with
  `rtl_sdr -f 438900000 -s 1024000 -g 30 all.u8` on 2026-12-09.
- **Processing:** `tools/eye_plots.py all.u8 MARKS docs/screens`, where MARKS lists each mode's start time in the
  recording. It demodulates FM in software (numpy only) and uses the first 4 bursts after each mark. The eye and
  the levels come from the frame after the preamble, without the first 40 ms after key-up or the unmodulated
  carrier before unkey. The 9600G preamble is scrambled flags, which look like data, so there the whole burst is
  used. The spectrum is drawn for the whole burst and for the frame alone. The script's docstring has the details.

Numbers from this recording (they are also printed on each figure):

| Mode | At the symbol instants | Peak deviation | Eye opening | 99% bandwidth (frame) | Carrier offset |
|---|---|---|---|---|---|
| 1200A | tones 1178 / 2216 Hz | 1636 Hz (RF) | 14.2 | 5.0 kHz | -110 Hz |
| 1200AI | tones 1176 / 2219 Hz | 1665 Hz (RF) | 14.2 | 5.0 kHz | -118 Hz |
| 3600QI | EVM 22% | 1150 Hz (RF) | 4.4 | 4.8 kHz | -122 Hz |
| 4800GI | ±1198 Hz | 1388 Hz | 23.9 | 5.2 kHz | -125 Hz |
| 9600CI | ±2650 Hz, inner 0.34 of outer | 2918 Hz | 79.1 (worst adjacent pair 25.5) | 8.8 kHz | -122 Hz |
| 9600GI | ±2933 Hz | 3449 Hz | 20.8 | 10.5 kHz | -117 Hz |
| 19200CI | ±3415 Hz, inner 0.34 of outer | 3821 Hz | 56.2 (worst adjacent pair 19.0) | 11.0 kHz | -127 Hz |
| 9600G | ±2978 Hz | 3425 Hz | 20.3 | 10.4 kHz (whole burst) | -118 Hz |

Against the same measurement on build p71 (2026-12-08), before patch 0069, the eye openings went 67.5 to 79.1
(9600CI), 15.2 to 20.8 (9600GI), 34.3 to 56.2 (19200CI) and 16.7 to 20.3 (9600G); the slower modes are unchanged.
On p71 the RTOS tick interrupt ran from flash and could hold off the software modulator's 40 kHz sample interrupt
for up to 62 µs, so about 1 symbol in 250-290 at 9600 baud came out at reduced deviation; the SDR counted 0 such
symbols in 35,722 on p73.

- **Eye opening:** the separation of the outer clusters divided by the sum of their standard deviations. For
  QPSK it uses the I and Q clusters.
- **Carrier offset:** includes the RTL-SDR's own frequency error.

## 40 bursts per mode (2026-12-09, build p77)

The same measurement with ten times the bursts: radio 1 on build p77 (main 7d723f0, the receive changes only; the
transmit path as p73) sent 40 AX.25 connect attempts per mode, each mode recorded to its own file
(`EYE_BURSTS=40 EYE_WINDOW_S=200 tools/eye_plots.py modeN.u8 "[(N, 1.0)]" OUTDIR`). Figures:
`screens/eye40_<mode>.png`.

| Mode | At the symbol instants | Peak deviation | Eye opening | 99% bandwidth (frame) |
|---|---|---|---|---|
| 1200A | tones 1180 / 2217 Hz | 2312 Hz (RF) | 11.4 | 5.2 kHz |
| 1200AI | tones 1177 / 2218 Hz | 2035 Hz (RF) | 12.1 | 5.2 kHz |
| 3600QI | EVM 35% | 1744 Hz (RF) | 2.9 | 5.2 kHz |
| 4800GI | ±1182 Hz | 2096 Hz | 9.1 | 5.2 kHz |
| 9600CI | ±2646 Hz, inner 0.34 of outer | 3542 Hz | 24.2 (worst adjacent pair 7.7) | 8.8 kHz |
| 9600GI | ±2887 Hz | 4310 Hz | 12.8 | 10.2 kHz |
| 19200CI | ±3418 Hz, inner 0.34 of outer | 4783 Hz | 16.5 (worst adjacent pair 6.0) | 11.5 kHz |
| 9600G | ±2979 Hz | 4153 Hz | 14.5 | 10.8 kHz |

The levels, tones and bandwidths match the 4-burst figures; the eye openings are lower and the peaks higher because
radio 1 reached the RTL-SDR about 15 dB weaker than in the first recording (each burst 35 dB above the noise floor,
against 46-56 dB earlier the same day, at the same 500 mW: the radio or the antennas had been moved when its battery
was changed). At that level noise puts about 1 % of symbols far from their level, spread evenly over every burst (per
burst 6-31 of about 1,380 9600CI symbols and 8-31 of about 2,760 9600GI symbols), which a few hundred symbols of the
first recording rarely showed and the opening (separation over the sum of the spreads) feels strongly. No burst stood
out, so these show no transmitter fault; one burst in the 9600CI recording was the hat's (50 dB, its own offset) and
was among the 40 used.
