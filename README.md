<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# PACKET/P

PACKET/P is a "packet first" firmware for the Baofeng DM-32UV and the Retevis RT3S / TYT MD-UV380 / MD-UV390, based on the [RadioFoundry](https://github.com/radiofoundry/radiofoundry) project.

- **Website:** [packet-p.github.io](https://packet-p.github.io/): the user guide, and installing the firmware from the browser
- **Source and releases:** [github.com/PACKET-P/PACKET-P](https://github.com/PACKET-P/PACKET-P) (this repository)
- **Issues:** [github.com/PACKET-P/PACKET-P/issues](https://github.com/PACKET-P/PACKET-P/issues)

## Disclaimer

- This firmware is an early proof-of-concept and may not be maintained long-term - Submit a PR, fork it, remix it.
- So far the only testing that's been done is over a bench
- The new packet modes haven't been tested for spectral purity etc
- No guarantees it won't brick your radio, although it *should* be recoverable

## Features

- Exposes a KISS interface over serial
- Exposes a TNC2 interface over serial (Settings > Connections > USB serial: Terminal, or Ctrl-C), and the same commands on the radio's Terminal
- Includes a packet terminal on the radio itself
- Connects to a remote (BPQ) BBS to send and receive packet mail
- Supports APRS beaconing, messaging, chat and digipeating.
- Operates as a standard FM Radio

Note: some RadioFoundry features (DMR voice, DMR text messages and data, APRS over DMR, DMR privacy, emergency,
roaming and trunking, P25, NXDN, the MMDVM hotspot, the single-frequency repeater, satellite tracking, broadcast FM and dual watch) have been removed to free up
resources.

## Modes

PACKET/P supports eight of the [NinoTNC](https://tarpn.net/t/nino-tnc/nino-tnc.html)'s modes.  Adding additional modes is limited by the available hardware in the radio:

- **The FM audio path:** The radio's audio is sampled at 8 kHz, which passes audio up to about 4 kHz.
- **The DMR baseband** The radio's DMR chip sends and receives 4-level FSK at a fixed 4800 symbols per second. 2FSK is possible by using the outer two levels.

## Supported

| Mode | Short name | SETHW save / temp | TX path | Status | Notes |
|---|---|---|---|---|---|
| GFSK 9600, AX.25 (G3RUH) | 9600G | 0 / 16 | Soft modulator | Bench tested | - |
| C4FSK 19200, IL2Pc | 19200CI | 1 / 17 | Soft modulator | Bench tested | TX deviation ±5 kHz on 70 cm, about ±2.6 kHz on 2 m ¹; CPU 43%, YMMV |
| GFSK 9600, IL2Pc | 9600GI | 2 / 18 | Soft modulator | Bench tested, node | CPU 37% |
| C4FSK 9600, IL2Pc | 9600CI | 3 / 19 | Soft modulator | Bench tested | CPU 28% |
| GFSK 4800, IL2Pc | 4800GI | 4 / 20 | Soft modulator | Bench tested | - |
| QPSK 3600, IL2Pc | 3600QI | 5 / 21 | Soft modulator | Bench tested | Flat or Mic Audio², CPU 19% |
| AFSK 1200, AX.25 | 1200A | 6 / 22 | Soft modulator | Bench tested | Pre-emphasised |
| AFSK 1200, IL2Pc | 1200AI | 7 / 23 | Soft modulator | Bench tested | Pre-emphasised |

1. The modulator reaches about ±2.6 kHz on 2 m. That is full deviation for 9600CI, about 85% for 9600G and 9600GI, and half of NinoTNC's 5 kHz for 19200CI.
2. QPSK 3600 is sent with half the usual pre-emphasis (3 dB per octave), so flat and de-emphasised receivers both decode it.

Not supported: NinoTNC's 300 baud and SSB modes (1000–1110). OFDM-FM was removed.

### Retevis RT3S / TYT MD-UV380 / MD-UV390

The RT3S carries five of the eight modes, bench tested against a DM-32UV: 9600CI and 4800GI (soft modulator; 9600CI
needs a 25 kHz channel), 3600QI (FM audio; receive misses about 1 frame in 10), 1200A and 1200AI (the radio's tone
generator). It has no 9600-baud modes: its receive audio stops at about 3.4 kHz. Frames (WhatsPac) works over 4800GI.
The port and its bench results are in [docs/RT3S-PORT-PLAN.md](docs/RT3S-PORT-PLAN.md).

## Developing

Read [CONTRIBUTING.md](CONTRIBUTING.md) before opening a pull request. See [docs/BUILDING.md](docs/BUILDING.md) to
test, build and flash an image, and [docs/DEVELOPING.md](docs/DEVELOPING.md) for the repository layout and the patch
workflow.

## Attribution

| Project | Author | Used for |
|---|---|---|
| [RadioFoundry](https://github.com/radiofoundry/radiofoundry) | Maintained by Spencer Fowler N4NQV & Alan Barrow KM4BA | Base firmware |
| [MMDVM-TNC](https://github.com/g4klx/MMDVM-TNC) | Jonathan Naylor G4KLX | C4FSK 9600 / AFSK 1200 modem reference |
| [NinoTNC](https://github.com/ninocarrillo) ([pymodem](https://github.com/ninocarrillo/pymodem), [N9600A-sim](https://github.com/ninocarrillo/N9600A-sim)) | Nino Carrillo KK4HEJ | IL2P spec + CRC trailer, mode numbering, GFSK/QPSK/C4FSK parameters |
| [pdn-soundmodem](https://github.com/packet-net/pdn-soundmodem) | Tom Fanning M0LTE | Soundmodem reference for the baseband modes |
| [QtSoundModem](https://github.com/g8bpq/QtSoundModem) / [LinBPQ](https://github.com/g8bpq) | John Wiseman G8BPQ | Modem reference; BBS command set and list format for the mail client |

## License

| Project | License |
|---|---|
| [PACKET/P (this project)](https://github.com/PACKET-P/PACKET-P) | MIT |
| [RadioFoundry](https://github.com/radiofoundry/radiofoundry) | MIT |
| [pymodem](https://github.com/ninocarrillo/pymodem) | MIT |
| [il2p-test](https://github.com/ninocarrillo/il2p-test) | BSD-3-Clause |
| [const-gen](https://github.com/ninocarrillo/const-gen) | BSD-3-Clause |
| [MMDVM-TNC](https://github.com/g4klx/MMDVM-TNC) | GPL-2.0-or-later |
| [gfsk-gen](https://github.com/ninocarrillo/gfsk-gen) | GPL-3.0 |
| [QtSoundModem](https://github.com/g8bpq/QtSoundModem) | GPL-3.0-or-later |
| [pdn-soundmodem](https://github.com/packet-net/pdn-soundmodem) | AGPL-3.0 |