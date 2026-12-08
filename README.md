# DM-32 Packet

*DM-32 Packet* is a packet first firmware for the Baofeng DM-32UV, based on the [RadioFoundry](https://github.com/radiofoundry/radiofoundry) project.

## Disclaimer

- This firmware is an early proof-of-concept and may not be maintained longterm - Submit a PR, fork it, remix it.
- So far the only testing thats been done is over a bench
- The new packet modes haven't been tested for spectrual purity etc
- No guarantees it won't brick your radio, although it *should* be recoverable

## Features
- Exposes a KISS interface over serial
- Exposes a TNC2 interface over serial
- Includes a packet terminal on the radio itself
- Connects to a remote (BPQ) BBS to send and receive packet mail
- Operates as a standard FM Radio

Note: DMR functionality has been (partially) removed to free up resources.

## Modes

DM-32 Packet supports five of the [NinoTNC](https://tarpn.net/t/nino-tnc/nino-tnc.html)'s modes.  Adding additional modes is limited by the available hardware in the radio:

- **The FM audio path:** The radio's audio is sampled at 8 kHz, which passes audio up to about 4 kHz.
- **The DMR baseband** The radio's DMR chip sends and receives 4-level FSK at a fixed 4800 symbols per second. 2FSK is possible by using the outer two levels.

### Currently supported

| Mode | Short name | Path | NinoTNC mode | MMDVM-TNC mode | Status |
|---|---|---|---|---|---|
| C4FSK 9600 baud, IL2P | 9600CI | DMR| 3 | 2 | Bench tested |
| GFSK 4800 baud, IL2P | 4800GI | DMR| 4 | – | Bench tested |
| GFSK 9600 baud, AX.25 (G3RUH) | 9600G | DMR (24 kHz copy, FM-keyed) | 0 | – | Simulated (pdn-soundmodem both ways) |
| QPSK 3600 baud, IL2P | 3600QI | FM | 5 | – | Untested |
| AFSK 1200 baud, IL2P | 1200AI | FM | 7 | – | Untested |
| AFSK 1200 baud, AX.25 | 1200A | FM | 6 | 1 | Works upstream |

The DMR chip shapes 4FSK for DMR receivers only, so 9600CI is shaped in software instead: see [docs/C4FSK-SOFT-SHAPING.md](docs/C4FSK-SOFT-SHAPING.md).

## Attribution

| Project | Author | Used for |
|---|---|---|
| [RadioFoundry](https://github.com/radiofoundry/radiofoundry) | Maintained by Spencer Fowler N4NQV & Alan Barrow KM4BA | Base firmware |
| [MMDVM-TNC](https://github.com/g4klx/MMDVM-TNC) | Jonathan Naylor G4KLX | C4FSK 9600 / AFSK 1200 modem reference, SETHW modes 1–2, IL2P test vectors |
| [NinoTNC](https://github.com/ninocarrillo) ([pymodem](https://github.com/ninocarrillo/pymodem), [N9600A-sim](https://github.com/ninocarrillo/N9600A-sim)) | Nino Carrillo KK4HEJ | IL2P spec + CRC trailer, mode numbering, GFSK/QPSK/C4FSK parameters |
| [pdn-soundmodem](https://github.com/packet-net/pdn-soundmodem) | Tom Fanning M0LTE | Soundmodem reference for the baseband modes |
| [QtSoundModem](https://github.com/g8bpq/QtSoundModem) / [LinBPQ](https://github.com/g8bpq) | John Wiseman G8BPQ | Modem reference; BBS command set and list format for the mail client |

## License

| Project | License |
|---|---|
| [DM-32 Packet (This project)](https://github.com/marrold/DM32-Packet) | MIT | 
| [RadioFoundry](https://github.com/radiofoundry/radiofoundry) | MIT |
| [pymodem](https://github.com/ninocarrillo/pymodem) | MIT |
| [il2p-test](https://github.com/ninocarrillo/il2p-test) | BSD-3-Clause |
| [const-gen](https://github.com/ninocarrillo/const-gen) | BSD-3-Clause |
| [MMDVM-TNC](https://github.com/g4klx/MMDVM-TNC) | GPL-2.0-or-later |
| [gfsk-gen](https://github.com/ninocarrillo/gfsk-gen) | GPL-3.0 |
| [QtSoundModem](https://github.com/g8bpq/QtSoundModem) | GPL-3.0-or-later |
| [pdn-soundmodem](https://github.com/packet-net/pdn-soundmodem) | AGPL-3.0 |