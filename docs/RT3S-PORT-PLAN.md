<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# PACKET/P on the Retevis RT3S (TYT MD-UV380 / UV390)

Status: plan agreed 2026-12-12, work on branch `rt3s`. Nothing run on an RT3S yet.

| Phase | State (2026-12-12) |
|---|---|
| 0 | Done: `./build.sh BOARD=mduv380` builds (patch 0123, the scripts). Flash 71 %, RAM 15 KB free, WhatsPac off |
| 1 | Code done, unflashed (patch 0124): `pcm_start` on the PWM path (with `flat`), `rx_flat`, `tx_done_cb`. Pre-equalisation waits for an SDR measurement |
| 2 | No code needed: the core falls back to the PHY session for transmit (`pkt_fm_c4` is false without `c4_start`); `hrc6000_air_fit` gives TX for both profiles; receive is the 8 kHz tap (`pkt_gfsk` tracks its own levels). Needs the bench |
| 3 | Code done, unflashed (patch 0125): `boards/uv380_family/softtx_uvf.c`, TIM5 at 24 kHz writing 0x04 from the BT 0.6 / 0.5 pulses (`src/pkt/pkt_gauss.h`). 4800 symbols/s only. **Off by default** (`air_soft` = CHIP): turn it on with the debug link's `DL_CHIP_AIR_SOFT` set 1 for the bench. Clipped samples in `uvf_softtx_clips` (VHF 9600CI will clip) |
| 4 | Started 2026-12-13. The packet screens at 160 x 128 in the UI simulator: they fit (RadioFoundry's 160 px class does the work); its layout check finds 0 problems in 1664 screens, no packet text shortened. The packet UI scripts run at both sizes (patch 0126). Only Frames (WhatsPac) uses Left / Right, which the RT3S lacks, and it is off there. Side keys: SK1 / SK2 take the packet functions in Settings > Keys. RAM for Frames (2026-12-13): network services trimmed (the IP stack and KISS over TCP kept), no DMR voice on STM32 (patches 0128, 0129), WhatsPac's receive buffers in the flash stub's idle 8 KB (patch 0130: line 3 KB, JSON 5 KB, about 50 channels in WPS's channel list against 38 before): **RAM 10.0 KB free with Frames on**. Frames' keys (patch 0131): without Left / Right the channel knob steps chats in a chat (Left / Right on the DM-32), Up / Down scroll; the list needs no change (Up / Down, the knob, long OK for the next unread). Its screens fit at 160 x 128 (simulator, map K). Releases (2026-12-13): `tools/package-release.py --board`, CI's image job a matrix (dm32, mduv380), `release.yml` builds and packages both into one release (`packetp-mduv380-<tag>.*`, 5 W only); each manifest carries the radio's packet modes (`tools/packet_modes.py`). A dry run (v0.2.0b1, on the VM) built both with no warning; the RT3S manifest has CODEC_HOST and PKT_FAST in `off`. The site (packetp-site branch rt3s): its own work. Open: the MD-UV390 Plus 10 W build (POWER=10w, untested) |

On the radio (2026-12-12/13, image f506ba8d, an RT3S as M9RLD-8 against a DM-32, 144.800, 50 mW): boots, factory
calibration read, storage claimed (stock bytes dumped first). **1200A: 6 of 6 APRS messages acked first try, both
ways, 0 bad frames.** RF into the USB cable dropped the RT3S's USB link twice while transmitting (the radio kept
running): moving the antennas fixed it.

Image 1e424057 (2026-12-13, patches to 0131): flashed keyless through the stub (`stubtool --board mduv380
--rfoundry-enter --write-app`, 11 s); settings, callsign and storage kept. A second stub flash with Frames opened
(its buffers lent) loaded and verified cleanly, so the hand-back works. **1200AI: 6 of 6 messages acked first try, both
ways; 1200A again 4 of 4.** Frames opens (its settings with no station set).

**Frames live over the air (2026-12-13), the first 4800GI on the RT3S:** a PACKET VFO on 438.800 in 4800GI (transmit
through the HR_C6000's physical layer, receive on the 8 kHz copy), 50 mW, to the P4 node M9RLD-10, `C SIPBPQ`, `WPS`:
online in 20-25 s, the catch-up and the chat drawn at 160 x 128, **3 of 3 direct messages acknowledged by WPS**, the
link 15 I-frames out / 22 in with no retry, the 4800GI decoder 0 bad frames (IL2P corrected 2). WPS knows a user by the
callsign without its SSID and keeps one connection each: as M9RLD-8 the RT3S's login dropped another M9RLD client's,
and its messages never reached WPS; as M6IJY-8 (its callsign since) all went through.

**3600QI (2026-12-13, 438.800, APRS messages):** RT3S to DM-32 31 of 31; DM-32 to RT3S 29 of 32 (misses intermittent,
no bad frames counted). The RT3S's receive tap shows a healthy level (peak 14 200), the squelch-gated stream, and an 8
dB rising tilt (DM-32 sends pre-emphasized, `rx_flat` takes de-emphasis off). Open: a late squelch or the tilt.

**9600CI (2026-12-13):** DM-32 to RT3S 8 of 8 (the 8 kHz copy); RT3S to DM-32 through the PHY 6 of 11. RTL-SDR, 4
status frames each, `tools/eye_plots.py`:

| RT3S 9600CI | Outer (target 2500 Hz) | Inner/outer | Peak | Eye opening | 99% OBW |
|---|---|---|---|---|---|
| HR_C6000 PHY (DMR RRC pulse) | 3062 Hz | 0.29 | 4373 Hz | 6.1 | 10.0 kHz |
| MOD1 soft modulator, 160 ppb | 1500 Hz | 0.34 | 1732 Hz | 23.9 | 5.5 kHz |
| MOD1 soft modulator, 95 ppb (patch 0132) | 2533 Hz | 0.33 | 2831 Hz | 41.2 | 8.2 kHz |
| (DM-32 soft modulator, EYE-DIAGRAMS.md) | 2650 Hz | 0.34 | 2918 Hz | 79.1 | 8.8 kHz |

Soft modulator: 18.3 us a tick on average (23.8 at most), 44 % of the CPU while sending, no underrun. No spur at
+-12.5, 24, 48, 72 or 96 kHz above the measurement floor (-44 dBc soft, -39 dBc PHY; an 8-bit RTL-SDR a few metres
away: an attenuator and more averaging to look deeper). The lines in the preamble's spectrum are its own FM sidebands at multiples of 2.4 kHz, each within
1.5 dB of the Bessel levels for a 2.4 kHz tone at index 1.05; nothing above -45 dB off that grid. 9600CI needs a 25 kHz
channel on both radios (99 % OBW 8-9 kHz, the preamble's lines out to +-9.6 kHz), as `pkt_mode_wide` already says.

**Decode with the soft modulator on (95 ppb, 2026-12-13, against the DM-32, 438.800):** 9600CI 20 of 20 frames, 4800GI
20 of 20, every message acked first try (PHY 9600CI: 6 of 11). 17-18 us a tick, 41-44 % of the CPU while sending.

**9600CI on 2 m (2026-12-24, patch 0168), RTL-SDR, 145.200 into a dummy load:** a 0x04 step is a third as many Hz as on
70 cm, so +-2.5 kHz needs 181 steps of the 127 there are, less the 37 of this radio's reference offset on one side. The
top two levels nearly merged, and pdn-soundmodem decoded none. Now the synthesizer takes the offset over when the
levels don't fit (94 ppb a step, measured), and they are scaled down together. 4800GI fits and is unchanged, as is 70 cm.

| RT3S 9600CI, 145.2 MHz | Outer | Inner/outer | Worst pair's opening | pdn-soundmodem |
|---|---|---|---|---|
| Before | 1918 Hz, 460 Hz off center | 0.44 | 2.5 | 0 of 4 |
| Offset in the synthesizer, outer levels clipped | 1977 Hz | 0.43 | 4.3 | 0 of 8 |
| Scaled to fit as well (0168) | 1776 Hz | 0.33 | 5.3 | 4 of 8 |
| The same, SDR closer (21 dB above the noise) | 1784 Hz | 0.33 | 8.7 | 12 of 12 |

The first three were only 17 to 20 dB above the noise. Not yet received by another radio on 2 m: too little gets out of
the dummy loads. On 70 cm against a DM-32UV at 5 W, 9600CI and 4800GI are 8 of 8 each way. The other modes are the same on both bands: 4800GI +-1155 Hz, 1200A and 1200AI 1.69 kHz peak, 3600QI 27 % EVM.

**Audio modes on a PACKET channel (2026-12-24, patch 0169):** 1200A was not received there at all, 0 of 10 from a
DM-32UV at -68 dBm on 144.800, though an FM channel on the same frequency gave 3 of 3. The core keeps the speaker path
shut on a PACKET channel, and on this radio that path (4:0x36) also feeds the I2S stream the decoder reads, so it got
all-zero samples. The path now stays open there with the amplifier muted, while an audio mode's receiver runs:
**10 of 10 each way** (500 mW). 1200AI and 3600QI use the same path and are not yet tested on the radio with the fix.

**A faster receive copy (2026-12-13, diagnostics image with `CONFIG_AIR_RAW`), the DM-32's CLK_MGR idea:** the HR_C6000's
audio runs off its codec clock, PLL 49.152 MHz / page 4 0xBA (4: 12.288 MHz, 8 kHz). The I2S block rate follows 0xBA
exactly (3: 10.7 kHz, 2: 16 kHz; 1 stops the audio; the frame divider 0x32/0x33 changes nothing), and so does the
receive copy (`air tap`: 15 900 samples a second at 0xBA = 2, no half lost: the 9600GI preamble's 4.8 kHz phase runs
steady across the 256-sample halves). But the band doesn't follow: a DM-32 9600GI frame on the packet tap in the wide
DMR set-up (AT1846S 0x58 = 0x9CDD, every audio filter off) is flat to 3 kHz, -3 dB 3-3.5 kHz, -10 dB 3.5-4, -18 dB
4-4.5, -29 dB 4.5-5 kHz: the same edge as at 8 kHz, set before the copy (the AT1846S's audio output, most likely its
own DSP rate). `decode_raw gfsk9600` finds no sync in any capture, plain or with a first-order boost. So 9600-baud FSK
is out on this radio without a hardware modification; 9600CI (4800 baud) fits under the edge.

**The clock (2026-12-13, patch 0134):** `platform/stm32f4/rtc_stm32.c`, the MCU's RTC on the 32.768 kHz crystal as
`board.rtc` for every STM32 board whose clock set-up starts the LSE (the RT3S, DM-1701, MD-380, MD-9600). UTC in the
RTC's 24-hour calendar (2000-2099), "set" marked by a magic in RTC_BKP17R. On the RT3S: no errors (the crystal runs),
set over the debug link and kept to the second through a restart (the time after the reboot came from the RTC); the
calendar rolls a leap day into March, a year end, a 30-day month end, the 2096 leap day and the last second of 2099,
the weekday right each time (read raw from TR / DR). Switched off and on with the USB cable in: the time kept to the
second. Not yet: the same unplugged (the cable's USB power may have kept the RTC up).

## Scope

The RT3S is RadioFoundry's `mduv380` board (`boards/mduv380`, `boards/uv380_family`): STM32F405 at 72 MHz,
HR_C6000 modem, one AT1846S, 160 × 128 colour LCD, USB. RadioFoundry already runs on it, so the port is PACKET/P's
patch series built for a second board, plus the board hooks the packet modes need.

The radio has no path for the 9600-symbol/s modes without a hardware modification, and modded radios are out of scope
(user, 2026-12-12). Five of the eight modes are planned:

| Mode | TX path on the RT3S | RX path on the RT3S | Phase |
|---|---|---|---|
| 1200A, 1200AI | AT1846S tone generator (upstream `afsk_uvf.c`) | FM audio on I2S (upstream APRS) | 1 |
| 3600QI | PWM on PC8 into the HR_C6000 mic input (upstream `uvf_pwm_audio`), pre-equalised | FM audio on I2S, receive filters off (`rx_flat`) | 1 |
| 9600CI | HR_C6000 4FSK PHY (`hrc6000_air.c` session), later the MOD1 soft modulator | HR_C6000 FM receive copy, 8 kHz (`stm32_hrc_baseband`), `CONFIG_PKT_C4_TAP` receiver | 2, 3 |
| 4800GI | HR_C6000 PHY outer symbols, later the MOD1 soft modulator | the same 8 kHz copy | 2, 3 |
| 9600G, 9600GI, 19200CI | none | none | not carried: the receive audio stops at about 3.4 kHz before the HR_C6000's copy, whatever its rate (measured, below), and the soft modulator's 24 kHz tick is 2.5 updates a 9600-baud symbol |

## What the RT3S has (facts from RadioFoundry's specs)

All measured on the DM-1701 / UV380 family by RadioFoundry, not by us. Sources: `docs/spec/hardware-dm1701.md` 21.3
("Audio paths for USB audio"), `docs/spec/modem-hrc6000.md` 8.1 and 10, `docs/spec/hardware-mduv380.md`.

- **No MCU audio into the chip's FM chain over I2S, TX RAM or the prompt FIFO.** The chip's FM transmit chain takes
  only its codec ADC.
- **PWM on PC8 (TIM8 CH3) into MIC_P / MIC_N works without a mod.** It is the upstream `fm_tx_inject` (behind
  `CONFIG_NET_USRP`): 72 kHz carrier, 9 periods a sample, DMA-fed. Response with 0x34's processing off: 0 dB to 1 kHz,
  −3.5 dB at 2 kHz, −5.3 dB at 2.5 kHz, −7 dB at 3 kHz, nothing at 3.8 kHz. SINAD 14–15 dB.
- **HR_C6000 MOD1 offset (page 4 0x04) moves the carrier, flat to 6 kHz**, about 75 Hz a step (57 Hz at 1 kHz),
  signed byte, about 6 bits at normal deviation. It skips the codec. Writes go over the bit-banged config port (U_SPI,
  PE2–PE5, about 1–2 Mbit/s): about 32,500–37,500 writes a second takes the whole CPU. SINAD 12.7 dB at 1 kHz with
  microsecond timing.
- **HR_C6000 4FSK PHY** (`modem-hrc6000.md` 10.3): 4800 symbols/s (and 2400), 2 or 4 levels, DMR's root-raised-cosine
  pulse only. The core sends 288-bit TX RAM halves, one per 30 ms slot. The first symbol goes out 30–60 ms after
  key-up, and about 28 ms of idle follow the last one. Outer deviation from Mod1/Mod2 (0x46/0x45), about 23.8 Hz a
  Mod1 step. NXDN and C4FM already use it.
- **Receive.** (a) The I2S stream: FM audio, squelch-gated, after 0x34's de-emphasis and filters. (b) The FM receive
  RAM copy (`modem-hrc6000.md` 10.6): 8 kHz, ungated, every filter off, flat from about 300 Hz with a fixed sub-audio
  high-pass about 20 dB down below 300 Hz. NXDN at 4800 and 9600 bit/s (4800 symbols/s) decodes through it. Nothing
  faster reaches the MCU.
- **The AT1846S** sets the receive bandwidth (its 0x30 / bandwidth tables), and its baseband filters are off in the
  DMR set-up (0x40 bit 0).
- **CPU**: a Cortex-M4F at 72 MHz with an FPU, against the DM-32's CK803S at 168 MHz with no FPU. The 24 kHz receivers,
  the heaviest, are not carried here.
- **Flash / RAM**: 720 KB app region (flash sectors 3–9), 128 KB RAM + 64 KB CCM.

## Phase 0: build plumbing

1. `tools/build-image.sh` takes `BOARD=dm32|mduv380` (default dm32). The board picks the toolchain image (RadioFoundry's
   arm image for mduv380), the configuration and the output name (`build/rfoundry_<board>_packet.*`). `build.sh`,
   `get-image.sh`, `ci.sh` and the release packaging follow `BOARD`. Release names: `packetp-mduv380-<tag>.*`.
2. **Configuration for mduv380.** Start from the DM-32 line and drop what is DM-32-only or unwritten for this board:
   - `CONFIG_STUB_ENTRY` (DM-32 flashing stub);
   - `CONFIG_CODEC_HOST=n` (patch 0073 is DM-32 only; the RT3S codec sits in flash sectors 10–11, never linked into);
   - `CONFIG_CLOCK` and so `CONFIG_PKT_WPS` (patch 0102's RTC is the HR_C7000's; the STM32 RTC is phase 4);
   - `CONFIG_PKT_GFSK_SOFT` stays harmless: without `c4_start` the core takes the PHY session (`pkt_fm_c4`).
3. **`CONFIG_PKT_FAST`** (new, default y; n for mduv380): 9600G, 9600GI and 19200CI become `PKT_PATH_NONE` in
   `src/pkt/pkt_mode.c`. SETHW refuses them, and menus and mode cycling skip them, through `pkt_mode_ok()` as today.
4. The image builds, and RadioFoundry's mduv380 host tests touched by the series pass. Find which DM-32 patches break
   the build for this board (hal fields added, hrc7000-only calls in core) and make them board-neutral.

## Phase 1: AFSK and QPSK

1. **1200A / 1200AI.** These should work as they are: TX through `uvf_afsk` (tone generator, retuned by TIM6), RX
   from I2S (`AUDIO_TAP_FM_RX`). Check that the IL2P bit hook (patch 0001) sees the I2S demodulator. Check that
   TXDELAY, the CSMA wait and the tail wake (0064) work without `tx_done_cb` (or add it: TIM6 knows the end).
2. **QPSK 3600 TX: `hal_afsk_t.pcm_start` on uv380.** Wrap the core's `gen` in a pull for `uvf_pwm_audio`. Build the
   PWM code for `CONFIG_PKT` too, not only `CONFIG_NET_USRP`. Mute the mic (0xE0 as `uvf_fm_tx_inject` does). End the
   transmission when `gen` returns 0, with `tx_busy` / `tx_stop` / `tx_done_cb`. `flat=true` turns off 0x34's
   pre-emphasis and band-pass for the burst. Pre-equalise the codec's roll-off (about +3.5 dB at 2 kHz, +5.3 dB at
   2.5 kHz; QPSK 3600 sits at 1650 Hz ± 900 Hz) with a short FIR in the board or in `pkt_qpsk`'s TX, and measure.
3. **QPSK RX: `rx_flat` on uv380.** Clear 0x34's de-emphasis (bit 5) and band-pass (bit 7) while QPSK listens, and
   put them back otherwise. The I2S stream stays squelch-gated: the QPSK receiver must cope with the squelch's start.
   If it can't, read the ungated RX RAM copy instead (as phase 2 does).
4. Test: RT3S ↔ DM-32 and RT3S ↔ hat in 1200A, 1200AI and 3600QI, the connected link, and mail against LinBPQ.

## Phase 2: 9600CI and 4800GI on the HR_C6000 PHY

1. The core already falls back to an air session when the board has no `c4_start`. The mduv380 board gives
   `board.air = &stm32_hrc_air` and `board.baseband = &stm32_hrc_baseband` (8 kHz). Check that
   `air_session_fit(board.air, pkt_air_c4fsk9600 / gfsk4800)` reports TX on the HR_C6000 profile set (`modem-hrc6000.md`
   10.1), and RX on the tap (`pkt_tap_open`: `rx_rate_hz` 8000, no `rx_start_at` needed at 8 kHz).
2. The DM-32 additions to the air and baseband interfaces (patches 0024 known gain, 0045 preamble tone DCD, 0052
   `rx_start_at`, `rx_rate_max_hz`, `now_us`) need values or NULLs in `hrc6000_air.c` / `platform/stm32f4/hrc/dmr_glue.c`.
   Give `now_us` (DWT cycle counter) for the bench counters, and work out the tap's counts per kHz, or let the receivers
   take the level from each sync.
3. **Deviation.** 9600CI outer ±2.4 kHz and 4800GI ±1.2 kHz through `tx_begin`'s Mod1/Mod2 scaling (calibrated for
   1944 Hz). Measure on the SDR. Wide (25 kHz) receive for 9600CI through the AT1846S bandwidth (`CONFIG_PKT_RX_WIDE`).
4. **The RRC pulse.** On the DM-32 the chip's RRC pulse made the hat retry (C4FSK-SOFT-SHAPING.md). Measure the eye and
   the hat's frame counts before deciding whether phase 3 is needed for 9600CI. 4800GI through the PHY's outer
   symbols worked on the DM-32 (3 of 3 at 1200 Hz).
5. **Turnaround.** The slot clock adds 30–60 ms before the first symbol and about 28 ms after the last. Fold the lead
   into TXDELAY (it counts as preamble only if the chip sends the preamble pattern in those slots: check), and measure
   against the hat as TURNAROUND.md did.
6. The sub-audio high-pass on the copy: check 4800GI's long runs (IL2P scrambles, so baseline wander should be small).

## Phase 3: the MOD1-offset software modulator

The RT3S version of the DM-32's `air_softtx.c` (patch 0041): a timer writes 4:0x04 = the calibrated offset + the
Gaussian-shaped symbol sum.

1. `hal_afsk_t.c4_start` and `hal_system_t.air_soft` on uv380, so `pkt_fm_c4` picks it for 9600CI (and 4800GI with
   `CONFIG_PKT_GFSK_SOFT`). The radio is keyed in FM with the mic muted and the chip's own modulation zeroed (0x35
   deviation 0, sub-tone off).
2. **The bus.** One register write = 3 bytes on the bit-banged U_SPI. Own it for the burst: no RSSI reads (as 0043),
   and no other HR_C6000 access from tasks or ISRs. Measure the write time at 72 MHz with tight GPIO code (BSRR, no
   HAL). Options if it is too slow: SYSCLK to 168 MHz for the burst (APB, TIM and I2C dividers follow), or a
   timer-triggered DMA to GPIOE->BSRR that clocks out a prepared write (as the backlight's TIM1 → BSRR DMA).
3. **Rate and spurs.** At about 32 kHz the hold steps' images sit at ±32 kHz with nothing to filter them. Patch 0119
   moved the DM-32 from 40 to 125 kHz for that reason. Measure the spectrum (tools/txspectrum, research/rf-spurs) and
   the eye at the rates reached. Resolution is 6 bits (about 75 Hz a step), against the DM-32's 29 Hz.
4. If it is clean enough, it is the default for 9600CI and 4800GI, and the PHY stays as the fallback through
   `air_soft`. If not, it stays a bench option. **Done (patch 0133, 2026-12-13): the default.**
5. Possible extra: QPSK TX through 0x04 with `flat`, if the PWM path's roll-off hurts in phase 1.

## Phase 4: radio-specific UI, clock, release

- **Screens.** Terminal, Monitor, Chat, Mail, station list, WhatsPac and the Packet settings were laid out for 240 × 320.
  Fit them to 160 × 128 (RadioFoundry's 160 px class: `docs/spec/ui.md` 2.5) and check with the UI simulator.
- **Keys.** The MD-UV380 has no P1/P2 and no top key (`hardware-mduv380.md` 5). Map patch 0115's side keys and the
  shortcuts (Hold OK, STAR-3-BACK mode cycling) to keys it has.
- **Clock.** An STM32 RTC `hal_rtc_t` for `CONFIG_CLOCK`, with GPS time on G models. That brings back `CONFIG_PKT_WPS`.
- **Release.** CI builds both boards. Release assets per board. The web flasher and the site need an RT3S entry
  (`packetp-site`; flashing through the TYT bootloader by DFU, PTT + SK1 at power-on).
- **Bench.** `flash.sh`, `stubtool` and the HIL scripts are DM-32-specific. For the RT3S: RadioFoundry's `rfoundry flash`
  over DFU, and the debug link over USB.

## Open questions

- An RT3S on the bench (and a UHF or VHF one?), and how it is flashed unattended.
- Default mode on the RT3S: 1200A as APRS, and 9600CI or 4800GI for packet once phase 2 is measured.
