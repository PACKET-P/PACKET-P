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

- **Transmitter:** DM-32UV radio 1, build p71 (commit cce7ae1 plus patch 0068), 500 mW on 438.800 MHz, its antenna
  a few metres from the receiver. Each mode sent 4 AX.25 connect attempts (SABM) with a 300 ms TXDELAY, driven over
  the debug link.
- **Receiver:** an RTL-SDR tuned 100 kHz above the signal, recorded with
  `rtl_sdr -f 438900000 -s 1024000 -g 30 all.u8` on 2026-12-08.
- **Processing:** `tools/eye_plots.py all.u8 MARKS docs/screens`, where MARKS lists each mode's start time in the
  recording. It demodulates FM in software (numpy only) and uses the first 4 bursts after each mark. The eye and
  the levels come from the frame after the preamble, without the first 40 ms after key-up or the unmodulated
  carrier before unkey. The 9600G preamble is scrambled flags, which look like data, so there the whole burst is
  used. The spectrum is drawn for the whole burst and for the frame alone. The script's docstring has the details.

Numbers from this recording (they are also printed on each figure):

| Mode | At the symbol instants | Peak deviation | Eye opening | 99% bandwidth (frame) | Carrier offset |
|---|---|---|---|---|---|
| 1200A | tones 1179 / 2216 Hz | 1634 Hz (RF) | 14.2 | 5.0 kHz | -118 Hz |
| 1200AI | tones 1176 / 2219 Hz | 1662 Hz (RF) | 14.2 | 5.2 kHz | -125 Hz |
| 3600QI | EVM 22% | 1149 Hz (RF) | 4.5 | 4.8 kHz | -128 Hz |
| 4800GI | ±1197 Hz | 1388 Hz | 23.6 | 5.2 kHz | -128 Hz |
| 9600CI | ±2645 Hz, inner 0.34 of outer | 2899 Hz | 67.5 (worst adjacent pair 22.1) | 8.8 kHz | -119 Hz |
| 9600GI | ±2917 Hz | 3503 Hz | 15.2 | 10.5 kHz | -112 Hz |
| 19200CI | ±3401 Hz, inner 0.34 of outer | 3813 Hz | 34.3 (worst adjacent pair 10.2) | 11.2 kHz | -130 Hz |
| 9600G | ±2972 Hz | 3456 Hz | 16.7 | 10.5 kHz (whole burst) | -119 Hz |

- **Eye opening:** the separation of the outer clusters divided by the sum of their standard deviations. For
  QPSK it uses the I and Q clusters.
- **Carrier offset:** includes the RTL-SDR's own frequency error.
