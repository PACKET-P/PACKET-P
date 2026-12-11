<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# DM32-packet: plan and status

NinoTNC-compatible packet modes on the DM-32UV, reached through RadioFoundry's existing APRS stack (messaging,
beacons, digipeater, iGate) and its KISS port, with KISS SETHW switching the mode. A private derivative of
RadioFoundry like DM32-dstar and DM32-pocsag: a patch series plus our own sources, built on the build VM.

## Decisions (user, 2026-12-06)

- Base: current RadioFoundry (352a320e) + patches, FM + DMR + APRS kept (DMR is needed: the FM receive copy and
  the baseband provider run on the HR_C7000's DMR set-up). No D-STAR in this image.
- Modes reached through the APRS stack, messaging first; also the KISS host port.
- SETHW: NinoTNC's numbers only (user, 2026-12-08; patch 0067): a one-byte N in 0-14 selects mode N and saves it,
  16+N selects it until restart; 15, 31 and above, and modes the radio can't carry, are refused; any other length is
  not ours (RadioFoundry's own SETHW frames). So 1 saves 19.2K C4FSK IL2Pc and 2 saves 9600 GFSK IL2Pc, as on a
  NinoTNC and the MMDVM_HS hat (firmware 0.2.4). 0 and 16 (9600 GFSK AX.25, G3RUH) since
  patch 0062; the radio holds that mode as 15 (PKT_MODE_G3RUH), since its records use 0 for "none" and a DMR channel's
  color code 0 must not read as a packet mode. The debug link takes 0 or 15.
- Paths: the DMR baseband (HR_C7000 4FSK) for C4FSK; the FM audio path (8 kHz PCM both ways) for everything else.
- Scope: "everything M0LTE's pdn-soundmodem has that the DM-32 can carry" (table below).
- No test partner hardware: verification is simulation against independent decoders (pymodem = Nino's reference
  modems, QtSoundModem, pdn-soundmodem's documented wire facts).
- Build VM: Vultr vx1-g-2c-8g-120s (lhr), left running; Docker toolchain image
  ghcr.io/radiofoundry/rfoundry-csky-gcc14:20261011b. Host in ../research/vm/state.env.

## Mode table

| NinoTNC | Mode | DM-32 path | Status |
|---|---|---|---|
| 3 / 19 | C4FSK 9600 IL2P+CRC (4800 sym/s 4FSK) | DMR baseband (hal_air provider) | air mode done: sim + pdn burst pass |
| 4 / 20 | GFSK 4800 IL2P+CRC | TX: the software modulator keyed in FM, Gaussian BT 0.5 at ±1.2 kHz (CONFIG_PKT_GFSK_SOFT, on in build.sh since 2026-12-08; before that the PHY's outer symbols, which the SDR measured at +48 % deviation and 7.2 kHz); RX pkt_gfsk on the flat copy (receive tap) | works on air vs the hat, 10/10 both ways (patch 0014), and 20/20 on the software modulator (build p71) |
| 5 / 21 | QPSK 3600 IL2P+CRC (1800 Bd on 1650 Hz) | FM audio, voice settings | modem done: sim, pymodem, corpus pass |
| 6 / 22 | AFSK 1200 AX.25 (APRS) | FM audio (RadioFoundry's own) | exists |
| 7 / 23 | AFSK 1200 IL2P+CRC | FM audio | to do |
| - | AFSK 1200 FX.25 (pdn afsk1200-fx25) | FM audio | later |
| 8-14 | BPSK 300/1200, QPSK 600/2400, AFSK 300 (HF modes) | FM audio | later, low value on FM |
| 2 / 18 | 9600 GFSK IL2Pc (pdn fsk9600-il2p) | the receive copy at 24 kHz, the FM-keyed modulator (patch 0052) | done |
| 0 / 16 | 9600 GFSK AX.25 (G3RUH; pdn fsk9600), "9600G" | as mode 2 (the 24 kHz copy into pkt_gfsk, the FM-keyed modulator at 9600 Bd, BT 0.5, 3 kHz), with HDLC, NRZI and the x¹⁷+x¹²+1 scrambler (patch 0062, src/pkt/pkt_g3ruh.c) | done: in simulation pdn-soundmodem decodes ours and we decode its fsk9600, both 10/10; on air against the hat's mode 0, 10/10 replies (2026-12-09); Dire Wolf and a stock NinoTNC still to check (TODO 10) |
| 1 / 17 | 19.2K C4FSK IL2Pc | to do on the DM-32 (TODO 12): receive on the 32 kHz copy, transmit by the FM-keyed modulator at about +-3.3 kHz outer (its ceiling; NinoTNC uses 5 kHz). The MMDVM_HS hat carries it (firmware 0.2.3) | refused |
| - | FreeDV DATAC, MS110D, ARDOP, OFDM-FM | none: too heavy for a CK803 without FPU, or > 4 kHz audio | not planned |

## Wire facts (sources: pdn-soundmodem docs/dev/mode-modulation-reference.md and Modems/*.cs, pymodem configs,
N9600A-sim, QtSoundModem)

- IL2P+CRC everywhere (max FEC, 16 parity a block; header type 1 when it fits; CRC = AX.25 FCS as four
  Hamming(7,4) codewords). Sync 0xF15E48, both polarities accepted.
- C4FSK 9600: 4800 Bd, dibit map 01 +3, 00 +1, 10 -1, 11 -3 (= DMR, = hal_air.h), Gaussian BT 0.6, 2.5 kHz outer.
  Preamble 0x77 (NinoTNC sends +3 +3 -3 -3), then 16 outer symbols 5D 57 DF 7F, then IL2P bytes.
- GFSK 4800: 2-level, 1 = +dev, 1.2 kHz (MSK), BT 0.5, alternating preamble, sync F15E48, raw IL2P bits.
- QPSK 3600: differential, 11 -> 0, 10 -> +90, 01 -> +270, 00 -> 180 deg, 1800 Bd on 1650 Hz, RRC ~0.3,
  zero-bit preamble (continuous reversals). pdn: only fractional-sps mode, decode on an integer upsampled grid.
- AFSK 1200 IL2P: Bell 202, 1 = mark, no NRZI, no bit stuffing, alternating preamble; IL2Pc per the v43 switch map.
- SETHW: KISS command 6, one byte. NinoTNC writes 0-14 to flash, 16-30 temporary; pdn echoes the frame back when
  applied. We echo it back too.

## Architecture

- `src/pkt/il2p.[ch]`: IL2P codec. Encoder byte-identical with the IL2P draft v0.6's example packets (S, UI and I
  frames; tests/test_il2p.c), apart from the header's max-FEC bit, which v0.6 calls reserved and we set as earlier
  drafts and Dire Wolf do; RS(255) generic, 2..16 roots.
- `src/pkt/pkt_air.[ch]`: C4FSK 9600 and GFSK 4800 as `air_mode_t`s (GFSK: transmit only on the radio) on RadioFoundry's air interface:
  TX symbol builder, head hook = IL2P header RS check (rejects false syncs), rx_frame = IL2P decode.
  tests/test_air.c runs them through RadioFoundry's air_softmodem + air_framer at 8 kHz.
- `src/pkt/pkt_il2p_rx.[ch]`: bit-stream IL2P hunter/deframer (either polarity, 1 bit sync tolerance) and the burst
  builder for the bit modems.
- `src/pkt/pkt_gfsk.[ch]`: GFSK 4800 at 8 kHz: exact-grid Gaussian TX; RX (also 9600 and 19200CI at 24 kHz) the
  low-pass evaluated only at the symbol instants from an 8-instant table, Gardner timing, envelope-midpoint slicer
  (docs/FSK-RX-CPU.md; before 2026-12-09: x6 / x4 to 10 points a symbol and a Dire Wolf style DPLL).
- `src/pkt/pkt_qpsk.[ch]`: QPSK 3600 at 8 kHz: exact 1/40-symbol grid (40/9 samples a symbol) for RRC 0.3 TX and the
  RX matched filter evaluated only at Gardner's two instants a symbol; differential decisions; fast acquisition
  loop while hunting, slow once a frame is in hand.
- `src/pkt/pkt_tables.h`: generated by tools/gen_tables.py (Gaussian pulse, RRC, low-pass, sine).
- Verification tools: tests/test_audio.c (channel model: fractional delay, ppm, inversion, noise, voice band,
  de-emphasis), tools/pymodem_check.py (Nino's pymodem decodes our WAVs), tools/corpus_check.py with
  tests/decode_raw.c (our receivers on real NinoTNC / QtSoundModem recordings and pdn transmissions).
  All run on the VM: tools/vm.sh '<command>'.
- `src/pkt/pkt_g3ruh.[ch]`: 9600 GFSK AX.25 (G3RUH, NinoTNC mode 0): the burst builder (RadioFoundry's HDLC encoder,
  then the scrambler, as 2-level symbols for the FM-keyed modulator) and the receive side (descrambler, then
  RadioFoundry's HDLC decoder) as a bit sink behind pkt_gfsk's 9600 slicer, kept in pkt_gfsk_rx_t's IL2P space.
  tests/test_g3ruh.c; tools/g3ruh_interop.sh (pdn-soundmodem both ways); tests/csky/run.sh (instructions a sample).
- `src/pkt/pkt_afsk_il2p.[ch]`: AFSK 1200 IL2P on RadioFoundry's Bell 202 modem: tone bits out, one IL2P hunter per
  demod path in (patch 0001 adds afsk_demod_t.bit_fn / bit_hold).
- `src/pkt/pkt_mode.[ch]`: mode table by NinoTNC number, paths, SETHW parse (tests/test_mode.c).
- Patch workflow: tools/prepare.sh (build/rf = pin + patches as git commits + src/pkt as core/pkt), edit,
  tools/mkpatch.sh NAME.

## RadioFoundry integration (patch series; pointers from the 2026-12-06 survey, RF 352a320e)

- Status: 0001-0009 written; the image builds clean on the VM (./build.sh: CONFIG_PKT=y, P25/NXDN/ES/dual watch off):
  RAM 191,824 of 211,456 B (90.7 %), image 667,828 B. RadioFoundry host tests on the patched tree (VM): aprsTest,
  aprsRadioTest 740, radioCoreTest 7195, settingsTest, airSoftmodemTest 18653: all pass. Nothing run on a radio.
  0003 air-modes-split (CONFIG_AIR_MODES = P25 || NXDN for the radio core's channel-mode code: CONFIG_AIR alone is
  the interface + provider, which PKT turns on) and 0009 settings-layout-test were not in the first plan.
- 0001 afsk-raw-bit-hook: done.
- 0002 config: CONFIG_PKT (config/features.mk APRS block ~304, FEATURES list ~356; core/config.h ~324 + #error
  deps; Makefile ~123 `CORE_DIRS += core/pkt`); aprs_cfg_t.modem (core/aprs/aprs.h:51, NinoTNC number, default 6)
  stored in settings_t reserved11[0] (settings.h:259; 0 reads as 6), cfg_from/to_settings (aprs.c:45/94); UI row
  "Modem" in core/ui/ui_aprs.c (copy AP_VIA: rows[] :47, names[] in aprs_item :238, value :314, cycle :382,
  skipping modes !pkt_mode_ok); strings TRN(APRS_LABEL_MODEM) + tools/i18n.py --sync.
- 0003 sethw: aprs_host.c:79 KISS_CMD_SETHW: pkt_sethw_parse; MODE persist -> aprs_set_cfg, temporary -> a RAM
  override; echo the frame back via a public wrapper of host_emit (aprs_ax25.c:485); LEVELS -> cfg.level.
- 0004 tx: aprs_rf_job_t (aprs.h:180) gains modem + a PCM generator / symbol burst; aprs_rf_take (aprs_ax25.c:1092)
  encodes per modem (AFSK: as now; AFSK IL2P: pkt_afsk_il2p_tones into aprs_s.tones; GFSK/QPSK: IL2P burst bytes,
  generator = pkt_gfsk/qpsk_tx_pcm; C4FSK: pkt_air_tx_build symbols). hal_afsk_t gains pcm_start(gen, ctx, level,
  flat): hrc_afsk.c fill() (:43) calls the generator instead of afsk_mod (2 ms timer, 32-sample chunks, interrupt
  context); flat = FM_BANDWIDTH b6/b4 off for the burst (new hrc7000 helper beside hrc7000_fm_tx, hrc7000.c:273).
  radio_sm.c KEYUP (:6121) dispatches.
- 0005 rx: aprs_rx_audio (aprs_ax25.c:950) feeds the selected receiver (afsk_demod with bit_fn for IL2P,
  pkt_gfsk_rx, pkt_qpsk_rx); GFSK listens with the band-pass off (hrc_afsk rx_start variant).
- 0008 c4fsk (written as 0008; 0006 = transmit, 0007 = receive): baseband TX = one-off air session burst on the APRS frequency (radio_sm: dmr_end, set_mode(DMR),
  rx(F, 12K5), air_session_open, prime, key_tx, go, wait AIR_TX_DONE, tx_off, clear, close, tune); RX = an air
  session instead of AFSK listening while the channel sits on the APRS frequency (aprs_rx_release first:
  air_take refuses while the FM copy is held, dmr_glue.c:548).
- RadioFoundry integration (patches): APRS config gets a modem setting (NinoTNC number); `aprs_rf_take` builds a
  job per modem (tones/PCM for audio modes, symbols for C4FSK); radio_sm runs audio jobs through the prompt FIFO
  (generalising the AFSK tone path to PCM) and C4FSK jobs through an air session on the APRS frequency; receive:
  audio modes on the existing 8 kHz FM copy (aprs_rx_audio dispatch), C4FSK with an air session while listening on
  the APRS frequency. SETHW in aprs_host's KISS handler; persistent modes saved in settings.

## Roadmap: a "connected packet first" radio (user notes, 2026-12-06; not started)

The user's direction for the next phase. The phased plan, with what exists today and the open questions, is
**docs/CONNECTED-PACKET-PLAN.md**; the notes below are the original list.

1. **Packet on the current channel.** Connected packet and KISS use the channel or memory the radio is on, not
   the APRS frequency. APRS beaconing keeps its own frequency from the APRS settings.
   - Today every packet path is gated on `aprs_rx_freq()` (radio_sm.c `pkt_air_rx_service`, aprs_ax25.c
     `aprs_ax25_rx_service`); that gate becomes "the channel is a packet channel / packet is on".
2. **"PACKET" on packet channels.** Where the home screen shows the channel's mode ("FM"), a packet channel shows
   "PACKET" (user, 2026-12-06).
3. **Packet mode per channel.** The modulation (NinoTNC mode number) as a channel setting, probably a new
   codeplug field (the D-STAR work's KV-key pattern, DM32-dstar/docs/ui-and-codeplug.md), with the
   Packet settings' mode as the default.
4. **No beacons during a session.** While a connected-mode link or a KISS session is active, APRS beaconing is
   held so the radio never leaves the channel or transmits over an exchange. Needs a definition of "KISS
   session active" (host traffic in the last N seconds?).
5. **A Packet settings section**, separate from APRS: mode, TXDELAY, persistence/slot, callsign/SSID, KISS on/off,
   and so on. APRS keeps the beacon/APRS-specific ones.
6. **TNC behaviour, on the radio and over serial.** A connected-mode AX.25 stack (connect, disconnect, I/S/U frames,
   T1/T2/T3, retries, window), a terminal screen in the UI, and a TNC2-style command interface on the serial port
   alongside KISS (`CONNECT`, `MYCALL`, ...). RP2350-node's pico-node fork already has an AX.25 L2 stack in Rust;
   for C on the radio a fresh or ported implementation.
7. **Packet mail from the radio:** read and send messages on a BBS (the RP2350 node's mailbox, or LinBPQ) through
   the connected-mode stack, with a simple UI flow (list, read, compose).
8. **Room: DMR and its vocoder may go.** If RAM or flash runs out, the user is happy to drop DMR and the vocoder,
   provided the glue the packet paths need is separated from the DMR stack first. Today the FM receive copy, the
   air provider (C4FSK, GFSK) and the receive tap all run on the DMR glue (platform/hrc7000/dmr_glue.c: its system
   interrupt, the slot engine's halt, the event queues sessions live in). DM32-dstar's CONFIG_PCM_AUDIO decoupling
   is a pattern. RAM is 94.4 % now (199,648 of 211,456 B), so a connected-mode stack will likely need this.

## Open questions and risks

- RadioFoundry's spec says the HR_C7000 continuous PHY (WORK_MODE 0x02) "never keyed on the bench"; its air
  provider transmits through the DMR slot PHY instead. DM32-dstar did key 0x02 against an MMDVM hotspot. Either
  route is possible for C4FSK TX; RX in sim uses the provider's soft modem on the flat discriminator copy.
- GFSK 4800 on the FM path needs a flat, DC-ish audio response. Sim (test_audio): flat path 10/10 down to 10.5 dB
  SNR; through de-emphasis + a 300 Hz high pass 0/10 even without noise. The HR_C7000 makes the FM path flat in
  software: FM_BANDWIDTH (0x500) b6 = band-pass, b4 = TX pre-emphasis (modem-hrc7000.md 858). So GFSK runs the FM
  path with both off (TX through the prompt FIFO) and receives the copy with the band-pass off (the same flat copy
  as modem-hrc7000.md 10.1). AFSK and QPSK keep the voice settings (they talk to mic/speaker radios). Whether the
  copy is truly flat to near DC with the band-pass off is still to measure (10.4).
- QPSK 3600 deviation: NinoTNC table says 5 kHz (disputed); use the AFSK level until measured.
- C4FSK noise knee in sim: full copy to ~22 dB per-sample SNR at 8 kHz, knee ~19 dB (pdn measures ~19.5 dB CNR
  narrow). Soft decisions / erasures in RS could buy a dB or two later.

## Status log

- 2026-12-06: refs cloned into ref/ (QtSoundModem, pdn-soundmodem, pymodem, N9600A-sim, il2p-test, gfsk-gen,
  const-gen). VM created. il2p codec + tests pass. pkt_air + air sim pass (C4FSK strict; GFSK-on-air informational: weak, as
  expected from a generic soft modem at 1.67 samples a symbol).
- 2026-12-06 later: GFSK 4800 and QPSK 3600 modems written. Sim: GFSK flat 10/10 down to 10.5 dB SNR (voice band
  0/10, as pdn found: needs a flat path); QPSK 10/10 to ~18 dB (flat) / ~22 dB (voice band). pymodem decodes our
  GFSK and QPSK WAVs (CRC good, 0 corrections). Corpus at 8 kHz: real NinoTNC qpsk3600 3/3, QtSM qpsk3600 10/10,
  pdn qpsk3600 10/10, pdn fsk4800-il2p 10/10 (a real NinoTNC decodes these), QtSM RUH-4800 7 (count unknown), pdn
  c4fsk9600 demo 1/1 through RadioFoundry's soft modem. User: do all builds and tests on the VM (tools/vm.sh).
- 2026-12-06 later: AFSK 1200 IL2P done (sim incl. voice band/twist/inversion; pdn mode 7 10/10; real NinoTNC
  afsk1200-il2p 6, count unknown). Mode table + SETHW parser done. Patch 0001 written. All tests pass on the VM.
- 2026-12-06 later: patches 0002-0009 written (config, AIR_MODES split, APRS Modem setting + UI + .po, KISS SETHW,
  transmit (pcm_start, flat FM_BANDWIDTH), receive (dispatch, rx_flat), C4FSK air sessions in radio_sm, settings
  layout test). Builds clean; RF host tests pass. DMR kept: the FM receive copy and the air provider run on the DMR
  glue (user: DMR may go if room is needed; it would need DM32-dstar's CONFIG_PCM_AUDIO-style decoupling first).
  Emulators (VM only, user): DM32EMU (MIT, /root/DM32EMU) boots the image to the FM home screen; UI/KISS smoke test
  in progress. dm32uv-qemu recipe in ../research/dm32qemu (no modem data path).

- 2026-12-06 night: transmit-to-receive turnaround (PACKET-HS-7021 tools/turnaround.py, hat CTURN; settings and method in docs/TURNAROUND.md). Radio hearing the
  hat N ms after the radio's own carrier dropped, 10 frames each:
  - hat preamble at its 8-byte floor: GFSK 10/10 at 70 ms and up, 7/10 at 50, 0-2/10 at 40 and under; C4FSK 10/10
    at 500 ms and up and 9/10 at 50-70 and 150 ms, but only 5-6/10 at 100-300 ms, 0-1/10 at 40 and under.
  - hat preamble 50 ms: C4FSK 10/10 at every delay down to 30 ms; GFSK 10/10 down to 30 ms, 9/10 at 20, 2/10 at 10.
  So the radio is listening again about 20-30 ms after its carrier drops; with a minimal preamble it needs longer
  to lock (C4FSK's soft modem, with no known gain, re-acquiring its level). Any sensible TXDELAY (>= 50 ms) is fine.
  Hat hearing the radio after its own 30 ms transmission (raw-bit capture): C4FSK 0.3-0.4 ms; GFSK about 1 ms
  typically (one run 6 ms, one 23 ms).
  Bug found by it and fixed: pkt_air.c sent the C4FSK preamble byte 0x77 as GFSK data bits (- + + + ...), not an
  alternating preamble; now 0x55 for 2-level (test_air checks both modes' preamble and spacer alternate). Radio
  re-flashed; GFSK and C4FSK still 10/10 both ways.
- 2026-12-06: patch 0015 boot-logo: the user's logo (splash/dm32_packet_logo.png, tools/gen_logo.py ->
  core/ui/splash_logo.h) in place of RadioFoundry's mark and name on a black boot screen; preview
  splash/boot_screen_240x320_3x.png (uiSim). Logo rendered from the user's SVG at 210 px wide, cropped. Not yet on the
  radio.
- 2026-12-08 (user): SETHW follows NinoTNC only: one-byte 1 and 2 now save modes 1 and 2, the old three-byte
  levels form is not ours (patch 0067 on the RadioFoundry side); the IL2P oracle test replaced by the IL2P draft's
  example packets. The MMDVM_HS hat follows in its firmware 0.2.4.

## Open items for the radio (in order)

1. DONE 2026-12-06 on DM32EMU (VM): APRS menu Modem row cycles through all five (docs/emu/*.png; Menu > 6 Tools >
   8 APRS, row 4); debug link answers over --uart-tcp; KISS SETHW: 0x15 and 0x05 echoed, 0x00 and 0x95 refused, 0x05
   saved (menu shows QPSK 3600). Key scripting: --no-idle-skip, 12M-instruction hold, 100M gap (/root/emu/nav.sh).
   The emulator can't carry packets radio to radio: its FM TX sends mic or a 1 kHz tone, not the prompt FIFO.
   Found (RadioFoundry, not ours): a debug frame in the same serial chunk right after a KISS frame wedges the debug
   link until a lone FEND (hostlink.c dispatch_main hands the chunk's rest to the KISS decoder; aprs_host.c
   serial_track leaves ser_open set). Not fixed yet.
2. Radio: AFSK 1200 still works (regression); QPSK 3600 and AFSK IL2P TX into a soundcard + pymodem (deviation
   check with the level setting); GFSK 4800 TX with the flat FM_BANDWIDTH, measure the deviation and the copy's low
   frequency response with the band-pass off.
3. C4FSK 9600: hrc7000_air provider TX on the bench (RF's spec: the DMR slot PHY route; 0x02 continuous never keyed
   by RF, keyed by DM32-dstar), RX through the soft modem on the flat copy.
4. Interop when hardware appears: a NinoTNC, Dire Wolf / QtSoundModem / pdn-soundmodem on a soundcard radio.
- 2026-12-06 later: 0010 hostlink-kiss-then-debug (verified in DM32EMU: KISS + debug ping in one write both answered).
  PARKED (user, review later): patches/parked/0011-packet-follows-channel.patch made APRS/packet follow the selected FM
  channel or VFO. The user's intended design instead: packet works on a chosen FM channel/VFO, and the packet modem
  overrides that channel's mode where needed (C4FSK on the DMR baseband on that frequency) without making every FM
  channel data-only. Rebuild without 0011 once the emulator agent is done with /root/pkt-fw.
- 2026-12-06 later: DM32EMU two-radio test (emu/: dm32emu-packet.patch models the prompt FIFO into FM TX; dm32dual
  runner; run_dual.sh + pkt_e2e.py: KISS frame into radio A, out of radio B). Radio A -> B: AFSK 1200, AFSK 1200 IL2P,
  QPSK 3600, GFSK 4800 all RECEIVED (GFSK also with the 1 kHz lead-in tone, after the fix below). Two firmware bugs it
  found, fixed: 0011 c4fsk-tx-closes-rx-session (C4FSK TX failed while a C4FSK receive session was open: now A sends,
  rf_sent=1, rf_failed=0) and pkt_gfsk.c envelope trackers (arithmetic-shift rounding biased the slicer at weak
  levels; symmetric rounding, x256; host test "weak" added). C4FSK B side not decoded: the emulator has no air-session
  PHY timing (SYS_PHY_RDY), an emulator gap, not a firmware result.
- 2026-12-06: shared with ../PACKET-HS-7021 (MMDVM_HS hat KISS firmware): pkt_limits.h (frame limits apart from
  pkt_air.h), pkt_il2p_rx_sync() (any sync; C4FSK's 5D57DF7F with inversion mask 0xAA), PKT_MODE_TABLE_EXTERNAL,
  C++ guards. Behaviour unchanged here; tests re-run on the VM: 17 / 4694 / 340 / 354 checks pass.
- 2026-12-06 evening, ON THE RADIO (vs the MMDVM_HS hat, PACKET-HS-7021; 438.800):
  - Flashed through the button-free stub; the backup is build/backup/progmem-before-packet-20261206-2006.bin.
  - C4FSK 9600 works both ways (10/10), with messages and acks. TXDELAY: the hat's preamble can go down to about
    7 ms, and the radio's minimum of 50 ms is enough (9/10; 10/10 from 70 ms).
  - Found and fixed: a stack overflow in the "dmr" task (2 KB) on every C4FSK frame received. pkt_air.c rx_frame
    kept enc + ax25 (1.5 KB) on the stack; they are now static (as pkt_il2p_rx's buffer). The radio rebooted on
    every receive. RAM is 92%.
  - Added patch 0012 debuglink-aprs-modem: APRS SET fields 27 modem (saved) and 28 modem_tmp; the view shows
    aprs.modem / modem_saved / modem_name and set.aprs_modem; rfoundry_debug.py `aprs set modem c4fsk|gfsk|...`.
    It shares aprs_set_modem() with KISS SETHW. The RF host tests pass.
  - GFSK 4800 on the FM audio path does NOT work on the radio, in either direction, at any level. The PLAN's
    choice (GFSK on the flat FM path) fails on hardware. Proposed: move it to the baseband air path
    (pkt_air_gfsk4800, as DM32-dstar carries D-STAR GMSK).
  - User chose all-baseband (RadioFoundry's P25 architecture: receive on the DMR-set-up copy, transmit on the PHY).
    Patch 0014 gfsk-baseband: PKT_PATH_BASEBAND for mode 4; TX = air session with pkt_air_gfsk4800 (the C4FSK
    code, generalized); RX = the hrc_baseband receive tap read every radio tick (10 ms; the tap holds 64 ms) into
    pkt_gfsk_rx. Not the session's soft modem: on the real capture it decodes 3/3 only with a known gain
    (counts/kHz 100-400), 0/3 with the DM-32's "unknown" (tests/decode_air_s8.c). TONES_BYTES 1024 -> 1536 (GFSK
    is 8 symbols a byte). GFSK left the FM path in aprs_ax25.c (the flat FM hooks stay, unused).
    Builds clean on the VM (RAM 199,648 of 211,456 B, 94.4 %); DM32-packet tests and the RF host tests pass. On
    the radio against the MMDVM_HS hat (438.800, tools/bench.py modes): GFSK 4800 10/10 hat -> radio and 10/10
    radio -> hat; C4FSK 9600 still 10/10 both ways. TXDELAY (tools/bench.py txdelay --mode gfsk): hat -> radio
    10/10 at every setting down to 0 ms; radio -> hat 10/10 down to 50 ms (the radio's minimum).
  - QPSK 3600 and AFSK 1200 IL2P are untested on air (the hat can't carry them).
