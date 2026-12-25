<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Plan: a "connected packet first" DM-32 (started 2026-12-06)

The next phase after the packet modes: make the DM-32 a packet radio first, an APRS radio second. This plan turns
the user's feature requests (2026-12-06) into phases. Nothing here is built yet; the open questions at the end need
answers before the phases that depend on them start.

## The requests

1. Packet uses the current channel or memory, not the APRS frequency. APRS beacons keep the APRS frequency.
2. A packet channel shows "PACKET" where the home screen shows "FM".
3. The packet mode (modulation) can be set per channel.
4. No APRS beacons during a connected-mode session or an active KISS session, so nothing is missed.
5. Packet settings get their own section, separate from APRS.
6. TNC behaviour, in the radio's UI and over serial.
7. Send and read packet mail from the radio.
8. DMR and its vocoder may go if RAM or flash runs out, once the glue the packet paths need is separated from the
   DMR stack.

## Where things stand

| Item | Today |
|---|---|
| Packet's frequency | Every packet path is gated on the APRS frequency: `pkt_air_rx_service` (radio_sm.c, patches 0008/0014) and `aprs_ax25_rx_service` (aprs_ax25.c, 0007) listen only when the FM channel's receive frequency equals `aprs_rx_freq()`; transmit goes out on `aprs_cfg_freq()` |
| Earlier attempt | patches/parked/0011-packet-follows-channel.patch made APRS and packet follow the selected FM channel or VFO. Parked by the user, whose intended design was: packet works on a chosen channel, the packet modem overrides that channel's mode where needed (C4FSK and GFSK on the DMR baseband on that frequency), without making every FM channel data-only. That is request 3 |
| Mode word on Home | `mode_word()` in core/ui/ui_screens.c (the top strip's left side: "FM", "DMR", ...); a list row in ui_menus.c builds the same word |
| Channel records | core/codeplug: channel kinds in codeplug_modes.h (`CODEPLUG_KINDS`, with a `CODEPLUG_KINDS_EXTRA` hook for out-of-tree modes); DM32-dstar added its mode as a channel kind plus KV keys in a high block (DM32-dstar/docs/ui-and-codeplug.md), a pattern to reuse |
| Settings | the packet modem lives in the APRS settings (patch 0004: `aprs.modem`, `modem_tmp`; UI in ui_aprs.c); TXDELAY, level and power are APRS settings |
| AX.25 | core/aprs/ax25.c is UI frames only (APRS). No connected mode anywhere in RadioFoundry |
| Serial | one host port (the programming cable's UART), shared by protocol: KISS, the debug link (patch 0010: KISS then debug in one stream), the MMDVM hotspot, PPP. core/aprs/kiss.c frames KISS |
| Beacons | core/aprs/aprs_beacon.c schedules them; the radio core keys them through `aprs_rf_start` |
| Room | RAM 199,648 of 211,456 B (94.4 %, 11.8 KB free); flash 670,768 of 880 KB (74 %, about 230 KB free) |

Where the RAM goes (the 2026-12-06 build's map, by directory): UI 47.9 KB, DMR-related 26.2 KB (core/dmr 9.5,
the DMR glue and vocoder 10.9, the MMDVM hotspot 5.7), radio core 9.6, the PCM stream mux (core/usbaudio) 6.6, APRS 6.1,
network services 5.6, storage 4.4, codeplug 3.9, debug link 3.5, SNMP 2.7, packet 2.5. DMR-related flash is about
148 KB.

## Phases

### Phase 0: room, measured first

A connected-mode stack, a terminal and mail screens will need several KB of RAM, more than the 11.8 KB free leaves
comfortable. Cheapest first, each a build switch, each measured:

1. Off: `CONFIG_HOTSPOT` (MMDVM hotspot, 5.7 KB), `CONFIG_SFR` (single-frequency repeater), `CONFIG_DMR_IP_GATEWAY`
   and what it pulls in (TCP, HTTP, rigctld, APRS-IS, mDNS, TFTP, SNMP: about 8 KB), `CONFIG_SATELLITE_TLE`,
   `CONFIG_BCAST_FM` if unwanted. Each removes features the user may want; the list goes to the user first.
2. The PCM stream mux (core/usbaudio, 6.6 KB) is built for APRS receive on boards without their own receive path; the
   DM-32 has its own (hrc_afsk), so it may not be needed. To check.
3. Only if that is not enough: DMR and the vocoder out. The packet paths depend on the DMR glue
   (platform/hrc7000/dmr_glue.c): its system interrupt feeds the FM receive copy (AFSK, QPSK), and the air provider
   (C4FSK, GFSK) and the receive tap halt the slot engine and live in its event queues. A `CONFIG_DMR=n` build needs
   that glue split from the DMR call stack first; DM32-dstar's `CONFIG_PCM_AUDIO` decoupling is the pattern. A
   sizeable job: its own sub-plan when needed.

**Done 2026-12-06:** build.sh now leaves out the hotspot, the single-frequency repeater, satellite tracking and
broadcast FM: RAM 199,648 -> 185,496 B (94.4 % -> 87.7 %, 25.9 KB free), flash 686,664 -> 601,720 B. On the radio
C4FSK and GFSK still pass 5/5 both ways against the hat. Network services stay until room is needed.

### Phase 1: packet on the current channel, mode per channel, "PACKET" on Home

- A **packet channel**: a new channel kind, PACKET (decided), with a packet section in the channel settings: the
  NinoTNC mode number, and later per-channel overrides (TXDELAY?). The VFO can be switched to PACKET as well.
- While a packet channel is selected, packet listens and transmits on its frequencies in its mode. The baseband modes
  (C4FSK, GFSK) take the radio out of FM while listening, as now; the audio modes (AFSK, AFSK IL2P, QPSK) listen on the
  FM path. Ordinary FM channels are untouched.
- The gates change from "on the APRS frequency" to "on a packet channel" in `pkt_air_rx_service`,
  `aprs_ax25_rx_service` and the transmit side; the parked 0011 patch is the starting point.
- APRS keeps its own frequency for beacons and APRS messaging (request 1). How a beacon goes out while a packet
  channel on another frequency is selected is an open question (below).
- Home: `mode_word()` returns "PACKET" on a packet channel (and the channel list row the same). Possibly the mode as
  well where there is room ("PKT C4FSK").
- KISS SETHW keeps working: it changes the mode in use until restart (today's `modem_tmp`), on top of the channel's.
- The CPS web editor (site/) and CSV import/export get the new field, as DM32-dstar did (its patch 0012).

**Done 2026-12-07 (patch 0017 packet-channels):**
- `RADIO_MODE_PACKET`: a channel's mode byte 6 in the record, its packet mode in the color code nibble; the VFO's
  in its color code field. The board runs it as FM (or DMR while a baseband mode's session holds it). Speaker silent
  except while monitoring; PTT refused (TXDENY_MODE); battery save stays off; bandwidth and tones apply.
- Packet follows the selected PACKET channel or VFO: receive on its frequency in its mode, the host's KISS frames
  out on its transmit frequency (`route_head()` keeps a burst to frames of one route); APRS's own frames keep the
  APRS frequency and modem (retune, send, return, as RadioFoundry's APRS already does).
- KISS on a PACKET channel passes any AX.25 frame both ways (connected mode: `ax25_decode_any()` for S and U frames
  without a PID; no UI-only rule, no token limit; our callsign as the source; the channel's frequency must be one we
  may use). Off a PACKET channel KISS behaves as before.
- KISS SETHW on a PACKET channel overrides its mode until a restart or a channel change; a change of the channel's
  own mode (tile, editor) clears it. Debug view: `aprs.pkt_ch`, `pkt_mode`, `pkt_override`.
- UI: Mode word PACKET (Home strip, channel editor, list); the channel editor's Mode steps FM -> DMR -> PACKET with
  a Packet mode row; the VFO's Mode tile cycles to PACKET; PACKET quick tiles with a Packet tile (short names).
  Screens: docs/screens/p1_*.png (uiSimPkt, the simulator with CONFIG_PKT; `chpkt:n,mode[,hz[,name]]`).
- On air (tools/pkt_channel_test.py, the radio's channel on the hat's frequency, the APRS frequency moved away):
  C4FSK 5/5 each way, a SABM each way through KISS; SETHW to GFSK 4800 then 5/5 each way and a SABM each way.
- Web CPS editor and CSV (patch 0018): Mode PACKET (offered with no radio connected, on a radio whose build reports
  PKT, or on a PACKET channel), a Packet section with the packet mode, width, tones and squelch; CSV Mode "PACKET"
  and a Packet Mode column. site/tests/packet.test.mjs (3 tests) passes in Node 22 on the VM; the editor's other
  codeplug, CSV, modes and editor tests pass too, except three that need fixtures the VM can't generate (they fail
  the same way without the change).
- Not yet: a beacon sent from a PACKET channel on another frequency, not exercised on air (it would transmit a real
  beacon on the APRS frequency).

### Phase 2: a Packet settings section

- New settings group "Packet": the default mode (for channels without one), TXDELAY, persistence and slot time,
  callsign and SSID for packet (default: the radio's callsign), KISS on/off, and later the connected-mode parameters
  (phase 4).
- APRS keeps what is APRS's: beacon interval, path, symbol, the APRS frequency and its own modem setting.
- Settings layout: new fields in the settings record (patch 0009's layout test guards it); the existing saved modem
  setting migrates once.

**Done 2026-12-07 (patch 0019 packet-settings):** Tools > Packet (key 9; Zones received stays on 0, Satellite moves
after it; Hotspot and Single-freq repeater hidden when not built), with: Default mode, TXDELAY, Persistence, Slot
time, KISS on USB (the same setting as APRS's), Session holds beacons (now "KISS beacon pause", patch 0096), SSID. Stored in 8 bytes appended to
settings_t (412 -> 420; an older record reads 0 = each default: C4FSK 9600, 300 ms, 63, 100 ms, 60 s, SSID 0).
- The default mode is a new PACKET channel's, the VFO's first and the fallback for a channel without a valid one;
  a saved KISS SETHW (0-14) on a PACKET channel also sets it.
- TXDELAY, persistence and slot apply to the PACKET channel's transmissions (carried in the job; RadioFoundry's
  CSMA uses them); APRS's own frames keep APRS's TXDELAY and fixed CSMA.
- The beacon hold time is the setting.
- Debug link APRS SET fields pkt_mode, pkt_txdelay, pkt_persist, pkt_slot, pkt_hold_s, pkt_ssid (view set.pkt_*).
- Checked on the radio: defaults read from the older record; the channel test passes at 300 ms and 50 ms TXDELAY;
  the radio's carrier for one KISS frame measured 479 ms at 300 ms and 237 ms at 50 ms (the hat's CTURN).
- Screens: docs/screens/p2_*.png. RadioFoundry host tests pass (radioCoreTest's flash-cut test follows the 8 bytes).
- APRS's own Modem setting stays in the APRS menu (APRS frames and APRS receive on the APRS frequency).

### Phase 3: hold beacons during a session

- "Connected session active": any connected-mode link not disconnected (phase 4).
- "KISS session active": KISS data from the host in the last N seconds (N a setting, default perhaps 60 s), or the
  host link in KISS mode.
- While either is true, `aprs_beacon` holds scheduled beacons (and smart-beacon triggers) until the session has been
  idle for a hold-off time. Manual "send beacon now" still works. The home screen shows it (a small "PKT" or "BCN
  held" chip).
- Small and testable on its own: can come before phase 4, driven by the KISS condition only.

**KISS part done 2026-12-06 (patch 0016):** with KISS on, a data frame from the host marks a session for 60 s
(`APRS_SESSION_HOLD_MS`); an automatic beacon that falls due meanwhile is held (`aprs.beacon_held` in the debug
view) and goes once the session has been idle that long; a manual beacon goes at once. Checked on the radio: a beacon
due at 30 s waited through a KISS frame every 5 s and went 56 s after the last one. The connected-link condition
joins it in phase 4; a Home chip for "held" comes with phase 2's UI work.

### Phase 4: AX.25 connected mode on the radio

- An AX.25 2.0/2.2 link layer in C (the radio has no connected mode at all today): SABM/SABME, UA, DISC, DM, FRMR,
  I, RR, RNR, REJ (SREJ later); modulo 8 first; timers T1 (adaptive from the measured round trip), T2, T3; N2 retries;
  window k (default 4) and PACLEN (default 128-256).
- One or two links at a time (RAM: about k x PACLEN x 2 per link, roughly 1-2 KB each, plus a receive reassembly
  buffer).
- Frames go out through the existing transmit path (the APRS queue's packet jobs) on the packet channel and mode;
  received frames addressed to our callsign go to the link layer instead of APRS.
- Reference designs: the RP2350-node fork of pico-node has a full AX.25 link layer in Rust (and NET/ROM, INP3); LinBPQ
  for behaviour. Clean-room C for the radio (RadioFoundry's AGENTS.md rule does not bind this private derivative, but
  pico-node is AGPL, so read it for behaviour, don't copy code into an MIT-derived image without deciding licensing).
- Tests: a host test of the state machine (scripted peers, lost and duplicated frames), interop with LinBPQ over KISS
  on the VM (RP2350-node's interop harness is a model), DM32EMU two-radio runs on the VM, then on air against the
  RP2350 node through the MMDVM_HS hat.

**Done 2026-12-07 (src/pkt/ax25_link, patch 0020 connected-mode):**
- The link layer: AX.25 2.0 modulo 8, written from the spec, portable (host tests: tests/test_link.c, 36 checks
  including 10/15/25 % loss and a digipeater path). Against LinBPQ over KISS TCP on the VM: 15/15
  (tests/link_bpq.py, `make -C tests interop-bpq`).
- In the radio: one link (state in a link record, ready for more), from our callsign with the Packet SSID, on the
  PACKET channel (its frames are K_L2 in the transmit queue, routed with the host's). Frames for its address go to
  it, not to KISS, while it is up or taking incoming links; incoming links only while KISS is off. Received data and
  "*** CONNECTED to ..." event lines go to a 2 KB ring for the terminal, the serial TNC and the debug link. An open
  link holds beacons (phase 3's connected-link condition).
- The transmit queue grew for it: 10 frames in a pool of four longest frames (was 2 frames). RAM 190,648 B (90.2 %).
- Debug link: APRS ops L2_CONNECT / L2_SEND / L2_DISC / L2_READ / L2_ACCEPT; view keys pkt.l2_*.
- On air (tools/l2_bpq_air_test.py): LinBPQ on the VM, the MMDVM_HS hat as its KISS TNC through an SSH tunnel
  (the hat's serial port bridged to TCP here; LinBPQ's node CALL-10). The DM-32 connects, gets the CTEXT, INFO, ?,
  BYE; the node connects to the DM-32, text each way, the DM-32 disconnects: 14/14, twice. A few T1 retries per run
  (tune with the phase 5 link settings).

**Checked against ax25sdl (2026-12-10, branch ax25_sdl, patch 0104):** `make -C tests sdl-traces` replays
packet-net/ax25sdl's golden traces (AX.25 2.2 exchanges whose expected frames, primitives, state, sequence variables and
timers come from the spec's prose; pinned in tools/fetch-refs.sh) against src/pkt/ax25_link through tests/sdl_driver.c.
CI runs it in the packet-tests step. 13 of the 25 apply to a 2.0 modulo-8 link (the rest need SABME/modulo 128, XID,
SREJ or our own receiver busy); two SABME traces run for information (we answer DM). The first run failed 6; all 13
pass now. Fixed:
- A disconnect asked for while our SABM is unanswered is held (figc4.2's save): UA brings the link up and DISC
  follows, DM ends it. `ax25_link_abort` keeps the old immediate stop, which the radio's cancel uses (patch 0104).
- RNR: a busy peer is polled when T1 runs out (T1 started, T3 stopped), not left to T3.
- RC counts tries from the first SABM: N2 SABMs in all (was N2 + 1). A DISC's RC starts at 0, so N2 + 1 DISCs, as
  figc4.4 t01 and figc4.3 draw.
- A held disconnect that a DM or the retries end is also confirmed (figc4.1 t01): a second event, DISCONNECTED.
- A SABM while connected raises the reset (DL-ERROR) alone; a new connection only when frames were lost, and then the
  queue goes (6.3.5).
- A DISC received while connected leaves T1 running into Disconnected, as figc4.4 t19 draws (harmless).

### Phase 5: TNC behaviour, UI and serial

Serial:
- A TNC2-style command mode on the host port, beside KISS and the debug link: `cmd:` prompt, `MYCALL`, `CONNECT call
  [VIA digi]`, `DISCONNECT`, `CONVERSE`/`TRANSPARENT` (and back with Ctrl-C), `MONITOR ON/OFF`, `KISS ON` (to KISS, as
  a TNC2 does), `PACLEN`, `MAXFRAME`, `FRACK`, `RETRY`, `TXDELAY`, `DISPLAY`.
- The host link picks the protocol by what arrives (patch 0010 already separates KISS and the debug link in one
  stream); plain text lines ending in CR would select the TNC. To design with the hotspot and PPP detection in mind.

**Serial TNC done 2026-12-07 (src/pkt/pkt_term, patch 0022 serial-terminal):** Ctrl-C on the host port opens a
TNC2-like terminal whatever the KISS setting (the TNC protocol claims 0x03; KISS output is held while it is open, in
RAM; the host link's TNC idle timeout leaves an open terminal alone through a new `holds` hook; 10 minutes without
typing closes it). Commands: Connect CALL [Via DIGI [DIGI]], Disconnect, Converse/K, MONitor ON|OFF (heard frames,
TNC2-style lines, at the prompt), MYcall [SSID], MODE (the PACKET channel's, a SETHW-like override), PACLEN,
MAXframe, FRACK, RETRY (the link's; saved Packet settings since patch 0029), TXDELAY (the Packet setting), DISPlay, KISS ON (leaves, KISS on), QUIT,
Help. A connect goes to converse mode (TNC2's auto converse); Ctrl-C back to cmd:; a disconnect brings the prompt
back. Host test tests/test_term.c (20 checks). On air through the hat to LinBPQ (tools/l2_bpq_air_test.py part 4):
Ctrl-C, DISPLAY, C, the node's CTEXT, INFO in converse, Ctrl-C, D, QUIT: 7/7.

**KISS return (2026-12-07, patch 0030):** KISS's return frame (C0 FF C0) on the serial port leaves KISS as a TNC2
does: the KISS setting goes off (saved; KISS ON at the prompt turns it back on) and the terminal's `cmd:` prompt
opens. A network KISS client's return frame is still ignored (its closing would turn the serial port's KISS off).
On the radio: KISS on, C0 FF C0 gives the prompt, DISPLAY answers, QUIT leaves KISS off, KISS ON turns it on again;
tools/l2_bpq_air_test.py 43/43 (two earlier runs 38/43, details not kept, and 42/43, an unanswered query with link
retries; the test runs with KISS off, so the new code isn't on its path).

**USB serial row (2026-12-10, patch 0097):** the Packet menu's "KISS on USB" is now **USB serial**: KISS, Terminal or
Off (OK steps on, hold steps back). Terminal (`aprs_cfg_t.pkt_term`, `SETTINGS_PKT_TERM` in `pkt_flags`) makes the
TNC2-like terminal the port's own: a letter, digit, space or Enter opens it with its banner and prompt, no Ctrl-C, and
it never closes for being idle. KISS ON at the prompt sets the row to KISS; KISS's return frame sets it to Terminal.
KISS and Terminal never both (KISS wins). Ctrl-C still opens the terminal for a while from KISS or Off. While the
terminal holds the port, a CPS's letter requests reach the terminal, not the CPS: set KISS or Off to program over USB
serial (the debug link is unaffected). APRS settings' "KISS on USB" reads Terminal in that case; turning it on is
KISS. Debug link field `pkt_term`; host test `test_serial_terminal_mode` (aprsRadioTestPkt).

**USB serial means what it says (2026-12-11, patch 0117, user):** one setting, Settings > Packet > USB serial (the
APRS settings' "KISS on USB" row is gone from packet builds).
- **KISS:** KISS only. Ctrl-C and KISS's return frame (C0 FF C0) are ignored, so an app that sends C0 FF C0 as it
  closes, or a TNC2 init string as it starts, leaves the next one KISS. Patch 0030's return to the prompt, and its
  saving Terminal, are gone from this setting.
- **Terminal:** the `cmd:` prompt on any key. `KISS ON` gives KISS **for the session** (`aprs_kiss_session`, RAM; the
  setting stays Terminal); Ctrl-C (with the SLOTTIME guard of patch 0099) or C0 FF C0 ends it, back at `cmd:`. A
  restart, or a change to USB serial, ends it too.
- **Off:** the port is the debug link's alone: KISS, `$` NMEA lines and Ctrl-C are ignored.
- Choosing KISS with APRS Scan on moves APRS mode to Hold and says so, as the APRS row did.
- The engine's KISS checks read the setting or the session (`APRS_KISS_LIVE()`). tools/l2_bpq_air_test.py sets
  Terminal for its terminal part (Ctrl-C now opens it on Terminal only). Host tests `test_serial_terminal_mode`,
  `test_usb_serial_kiss_strict` (aprsRadioTestPkt).

**The software modulator's tick at 125 kHz (2026-12-12, patch 0119, user):** the FSK modes (9600G, 19200CI, 9600GI,
9600CI, 4800GI) are drawn into the two-point modulator's bias by a timer tick (`platform/hrc7000/air_softtx.c`,
`docs/C4FSK-SOFT-SHAPING.md`). Its rate goes from 40 to 125 kHz (`TICK_US` 25 to 8). The bias holds each tick's value
with nothing to smooth it, so the steps' images ride on the carrier as sidebands at the tick rate. At 125 kHz they sit
further out and weaker. That was checked on the radio with an RTL-SDR, against 0118 alone, at 500 mW to 8 W.
- CPU while sending: about 28 % (11 % before). No late-tick restarts or underruns. The worst tick is 12.8 µs: longer
  than a tick, but harmless, since the position comes from the clock.
- `tools/txspectrum/`:
  - `capture.py` keys the radio in each mode through KISS while `rtl_sdr` records, logging each key-up;
  - `harmonics.py` measures the fundamental and its harmonics, and draws the plot;
  - `lines.py` lists the lines near the carrier per mode;
  - `sdr_offset.py` tells the radio's lines from the SDR's.
- Not tried yet: another station decoding each FSK mode from this build.

**PACKET/P's settings in the codeplug (2026-12-11, patch 0118, user):** the Codeplug Editor (packetp-site) shows and
sets them. They are keys of the codeplug's settings area (`docs/spec/codeplug-settings.md` 3, RadioFoundry's way
for settings the open-firmware layout has no field for), in a block of PACKET/P's own, 0x7000-0x70FF:
- Settings > Packet: Default mode, SSID, USB serial, KISS beacon pause, Mail BBS and the Link settings (TXDELAY,
  persistence, slot time, FRACK, RETRY, MAXFRAME, PACLEN, busy detect).
- APRS: mode, automatic beacons, modem, power, TXDELAY, interval, SmartBeaconing, symbol, digipeater, mute, chat
  group (the path, SSID and frequency were already in the codeplug's APRS record).
- Frames: station, node command, application, name, keep-alive, sound. Clock: time zone, daylight saving, GPS sync.
- `core/ui/ui_pkt_keys.[ch]` on the UI task: the keys go into the settings at start and when the codeplug or a key is
  written; when the settings change any other way (menu, debug link, terminal) a storage job writes every key from
  them (`codeplug_keys_sync`, new; unchanged keys write nothing), and once at start, so reading a radio shows its
  settings. A present key that couldn't be updated is put back, as RadioFoundry's rule says.
- The shared key tables take string rows (printable ASCII, a length range). `tools/check_keys.py`: 53 keys agree.
- Tests: `pktKeysTest` (28 checks, a real settings area), in CI's rf-tests with `radioKeysTest` and
  `codeplugKvTest`; packetp-site's `kv.test.mjs` (string keys) and `qdmr.test.mjs`.
- Not tried on a radio yet: a codeplug read showing the keys, and an edit written back.

**Commands on the radio's Terminal (2026-12-10, patch 0098):** disconnected, a digit key opens the editor for a command
line (OK still opens the station list). The line runs the serial terminal's commands through a second pkt_term on the
UI task (`aprs_host_radio_command`, `pkt_term_command`: no echo, no prompt): `C CALL V DIGI DIGI` (digipeaters, which
the list can't give), `DISP`, `MYCALL`, `PACLEN` ... The line ("cmd: ...", in our color) and the replies go in the
link's log (`aprs_l2_note`); a serial terminal that had read the log to the end skips them. QUIT, EXIT and KISS answer
"?Serial port only"; MON ON|OFF "?Use Packet > Monitor". MYCALL is now for the session on both terminals (RAM,
`aprs_l2_mycall`): `MYCALL CALL[-n]`, `MYCALL n` (the radio's callsign, SSID n), `MYCALL OFF` back to the radio's
callsign and Packet > SSID (it used to save the SSID). Not while a link is up. Host tests
`test_radio_terminal_commands` (aprsRadioTestPkt) and tests/test_term.c.

**Ctrl-C vs KISS SLOTTIME (2026-12-10, patch 0099):** the byte right after a FEND is a KISS frame's command byte, and
03 is SLOTTIME: LinBPQ sends `C0 03 0A C0` at start-up. A read that started at the 03 was taken for Ctrl-C, so the
terminal opened and held the port, the rest of LinBPQ's KISS went in as typing (`?EH`), and received frames stopped
reaching the host while the settings still showed KISS on. Seen in the emulator; a real serial port's small reads can
hit it too. Now a 03 opens the terminal only outside a frame, and right after a FEND only when the port was quiet for
250 ms first. The state is the previous byte's, kept across reads. Host test `test_kiss_slottime_not_ctrl_c` feeds the
frame split at every byte. LinBPQ's `KISSOPTIONS=NOPARAMS` worked around it in the demo.
**Settings are the radio's (2026-12-10, patch 0100):** the link runs on the PACKET channel's mode and the Packet
settings, so the terminals no longer change them. On the serial port MODE, PACLEN, MAXframe, FRACK, RETRY and TXDELAY
are read only: alone they show the value, with a value they answer "?Set in Packet settings" (they used to save it).
DISPlay stays there, read only, the link's values under "From Packet settings:". MYCALL (session) and MONitor still
set. On the radio's Terminal the command line is for what the station list can't do: Connect (with digipeaters),
Disconnect, MYCALL and Help (short lines for the screen); DISPlay and the parameters answer "?In Packet settings",
MONitor "?Use Packet > Monitor". tools/l2_bpq_air_test.py only reads DISPLAY, so it is unaffected.

**Fixed: C4FSK frames with the P bit set were often lost live (found and fixed 2026-12-07).**
- Symptom: connected mode with LinBPQ through the hat lost many of LinBPQ's I frames (P=1); LinBPQ polled and resent
  every FRACK, so text took 6-45 s. Isolated (the hat sending a frame every 2.3 s): P=0 and UI 10/10, the same text
  with P=1 5/10 and 3/10, every loss a bad IL2P header. GFSK 4800 was clean.
- Ruled out on the way: the receiver reopening, the soft modem's gain (patch 0024 gives it the DM-32's 5500
  counts/kHz anyway), the preamble, the timestamps, overruns, the IL2P decoder.
- Found with a capture inside the live session (patch 0025: a 4096-sample ring after the tap, frozen on a bad header,
  read over the debug link; tests/caps/live_bad0-2.s16): the framer's re-slice read two inner symbols (-1) as outer
  ones (-3), in two different header bytes, one more than the header's RS corrects. The hat's negative inner level
  lands near -40 against -33 nominal, and the shaping's ISI in -3 -1 -3 pushes it past the framer's fixed threshold
  (two thirds of the outer level fitted at the sync). P=1 changes the header bits enough to make that pattern.
- Fix (patch 0026, core/air/air_framer.c): in a locked 4-level frame the framer tracks where each of the four levels
  lands (decision directed, 1/16 a symbol, from the sync's fit) and slices midway between them. live_bad1/2 decode
  (0 before), the off-air P=1 copies 5/6 -> 6/6; `make -C tests caps` keeps them decoding. Live: P=1 10/10 twice,
  P=0 10/10, no bad headers; tools/l2_bpq_air_test.py in C4FSK with six I frames back from the node: 26/26, every
  exchange 2.7 s, no retries.
- The soft modem's own slicer change tried first (adaptive thresholds in air_softmodem.c) was dropped: the framer
  re-slices the soft values, so it changed nothing.

Radio UI (done 2026-12-07, patch 0027): Tools > Packet has Terminal and Monitor above the settings.
- Terminal: the link's log, the newest line at the bottom (followed while the view is at the bottom; Up / Down and the
  knob scroll), character-wrapped. The title says the state (Disconnected, "CALL ...", the peer, Disconnecting).
  Disconnected, OK asks for the station with the text editor's callsign keys ("CALL [DIGI [DIGI]]", the last one
  offered again) and connects; connected, OK types a line (sent with a CR, shown dim as "> text"); # disconnects or
  cancels a connect. The Packet list's Terminal row shows the peer while a link is up.
- Monitor: every frame heard, a TNC2-style line each (the same lines as the serial terminal's MON ON).
- The logs: the link's receive ring (2 KB) and the monitor ring (1 KB) are now logs with a running byte count; each
  reader keeps its position (the serial terminal and the debug link share one, the screens read the newest 1 KB on
  each draw), so the screens and the serial terminal both see everything. No new RAM for the logs; the screens' buffer
  is 1 KB. The UI's tick redraws a log screen when its log grew or the link changed.
- On air (tools/l2_bpq_air_test.py part 5, by the radio's keys over the debug link): Tools > Packet > Terminal, the
  node's call typed on the keypad, connect, the CTEXT, "I" typed and sent, the node's answer, # disconnects, Monitor:
  9/9 (the whole test 30/30).
- Screens: docs/screens/p5_*.png from the simulator (`pkt:term`, `pkt:mon` tokens), and p5_radio_*.png from the radio
  itself during that test.
- Still to do: canned lines and a "repeat last" (keypad typing is slow); long sessions are a serial-port job.

### Phase 6: packet mail (done 2026-12-07, patch 0028)

A BPQ-style mail client over the radio's connected-mode link: Tools > Packet > Mail, the BBS from the new Mail BBS
setting (Packet's last row; settings_t.pkt_bbs, 12 bytes appended: 420 -> 432).
- src/pkt/pkt_mail.c (portable, host-tested): connect; log in (a new user's name, our callsign, when asked; through a
  node: "BBS" at its prompt, or after 4 s of quiet following its CTEXT); LM (BPQ's list lines parsed, the @BBS run on
  or apart); R n (the header lines and text, the end line dropped); SP call, title, text a line at a time, /EX (the
  BBS's number for it); K n; B. A reply ends at the BBS prompt ("de CALL>"); a long list's paging prompt is answered;
  the link layer's "*** DISCONNECTED/FAILURE/BUSY" lines and the link going down end the session; time outs on each
  wait (90 s for a reply).
- It runs in the UI task: it reads the link's log at its own position (the reader phase 5 added) and sends with
  ui_svc_pkt_send_raw (not echoed into the log). The session lasts while Mail, a message or its text editor is on
  screen and ends ("B") 2 s after.
- Mail: the BBS's answer above the rows (Connecting, Logging in, "3 messages", "Sent: message 12", "Message #12
  Killed"), New message, Check for mail, then my messages (newest first, "*" not read, the sender on the right). A
  message: its header and text, scrolled; OK replies (To and "Re: subject" filled in); # twice deletes it. New
  message: To (callsign keys), the subject, the text (one paragraph, up to 199 characters), sent.
- Fetch on demand, no local store (flash wear, RAM): 12 list entries and a 1 KB message, 2.8 KB of RAM (93.2% used).
- Tests: tests/test_mail.c (39 checks, fed LinBPQ's real replies); tests/mail_bpq.py (`make -C tests interop-mail`,
  the client on the link layer over KISS TCP against LinBPQ 6.0.26.1's BBS: login as a new user, list, send, list,
  read, kill, leave, and the same through the node: 17/17). LinBPQ holds a new user's messages for the sysop by
  default (DontHoldNewUsers = 0): the test BBS (tests/bpq/mail/linmail.cfg) turns that off; a real BBS's new user
  sees their messages once the sysop lets them through.
- On air (tools/l2_bpq_air_test.py part 6, the radio's keys over the debug link, C4FSK through the hat to LinBPQ's
  BBS 2E0SIP-1): Mail BBS typed, Mail (connected, logged in, listed), a message to ourselves typed and sent, Check
  for mail lists it, read it, # # deletes it, leaving closes the link: 13/13 (the whole test 43/43).
- Screens: docs/screens/p6_*.png (the simulator: `pkt:bbs` sets the Mail BBS, a BPQ BBS stand-in answers at a call
  ending -1) and p6_radio_*.png from the radio during that test.
- Not yet: the client's status words are English (the BBS's own text is); bulletins (L, LB) and a message longer than
  1 KB (cut); a reply quoting the original; a choice of BBS beyond the one setting.

### Mail through another node (done 2026-12-25, patch 0172)

The node near us changes, our BBS doesn't. Mail BBS stays the home BBS; each time Mail opens, its rows are the ways to
it: Direct (as before), the stations connected to last and heard, then a callsign typed. No new setting: the way used
last is kept until the radio restarts, and a node connected to is then among the recent stations.
- Through a node: connect to it, "C <Mail BBS>" at its prompt (or after 4 s of quiet), its "Connected to" within 90 s,
  then the login as before, with longer waits. The node must have a route to the BBS (its NODES list). If the home
  node's call is the Mail BBS, "BBS" is sent there.
- A node that can't (BPQ's "Downlink connect needs port number", "Failure with", "Busy from"), a time out or a link that
  ends: Mail is back at the list, the reason above it, to try another.
- src/pkt/pkt_hop.h reads the node's answer, with no state, for Frames to use too (next: the same list there).
- A BBS's greeting ("[BPQ-...$]") now stops the "BBS" sent on a silence: a slow BBS could have taken it for an answer.
- Tests: tests/test_mail.c; tests/mail_bpq.py, two LinBPQ nodes over AXUDP, the near one with a BBS of its own; the
  simulator's PKT_MAIL_STEPS. Not yet on the air.
- Screens: docs/screens/mail_connect_through*.png (the simulator).

### Link settings (done 2026-12-07, patch 0029)

The radio's connected-mode link parameters are Packet settings, saved: FRACK (T1, 1-30 s, 4), RETRY (N2, 1-20, 10),
MAXFRAME (k, 1-7, 4), PACLEN (1-128, 128). settings_t grows by 4 bytes (432 -> 436; an older record reads 0, each
one's default).
- Tools > Packet: four rows after SSID (OK steps forward, held OK back: FRACK 1-30 s, RETRY 1-20, MAXFRAME 1-7, PACLEN
  32/64/96/128); the serial terminal's FRACK, RETRY, MAXFRAME, PACLEN commands read and save the same settings; the
  debug link: `aprs set pkt_frack|pkt_retry|pkt_maxframe|pkt_paclen N`, `set.pkt_frack_s` ... in the view.
- The link takes a change at once, on a link that is up too (l2_me copies them in at each step).
- RETRY now means retries after the first try, as in AX.25 2.2 and TNC2 (the link layer used to send N2 tries in
  all, one short): RETRY 2 with FRACK 2 gives up on a station that doesn't answer after 6 s (measured on air: 6.1 s;
  FRACK 3 RETRY 3: 12.1 s).
- Tests: settingsTest layout (436), radioCoreTest's flash cut moved to 476 (the records 220 + 256 bytes), test_link
  (SABM once and n2 retries); on the radio: an older record reads the defaults, set/reboot/read back, out of range
  refused, the terminal and the keys change them; tools/l2_bpq_air_test.py 43/43.
- Screen: docs/screens/p7_packet_link_settings.png (uiSimPkt since patch 0113: Settings > Packet > Link settings;
  first taken on the radio).

### The user's list (docs/TODO.md, 2026-12-07, patches 0031-0035; on the radio since build p26)

- **0031 Link settings submenu.** Tools > Packet: FRACK, RETRY, MAXFRAME and PACLEN move to a last row, Link
  settings (its own list, numbered 1-4). Packet has 12 rows, numbered by RadioFoundry's rule (item_num_set: 1-9,
  0 for the 10th, SSID; Mail BBS and Link settings unnumbered).
- **0032 Terminal: a digit key types.** Connected, a digit key opens the text editor with that press counted (4 once
  gives "G", 4 twice "H"; a held key its digit). OK still opens it empty; # disconnects, Up/Down scroll, Back leaves
  as before. Hint: "0-9/OK type  # disconnect  Back".
- **0033 Green LED on a PACKET channel's carrier.** The radio core lit the LED only on FM (or PACKET with Monitor).
  A PACKET channel runs the FM squelch (RS_RX on a carrier), so the LED now follows it; the speaker stays silent and
  nothing else that reads the receive state changes. Host test: aprsRadioTestPkt (a new build of aprsRadioTest with
  CONFIG_PKT, packet tests only: the APRS tests assume no packet session, which a host KISS frame opens).
- **0034 Mode short names.** Baud, modulation letter, I for IL2P: 9600CI (C4FSK 9600), 4800GI (GFSK 4800), 3600QI
  (QPSK 3600), 1200AI (AFSK 1200 IL2P), 1200A (AFSK 1200 AX.25). pkt_mode_short gives them to the Quick tile, its
  toast, Default mode, the channel editor and APRS's Modem row; the debug link keeps the full names (the test tools
  read them). The serial terminal's MODE takes the new names and the older words (C4FSK, GFSK, QPSK, AFSK, IL2P) and
  shows "9600CI (C4FSK 9600)".
- **0035 Pick a station.** OK on a disconnected Terminal, and the Mail BBS row, open a list: "Type a callsign..."
  (the editor, as before), then the stations the link connected to last (newest first; value "Recent", or how long
  ago it was heard), then stations heard on the PACKET channel (newest first, how long ago), each once. With nothing
  to offer the editor opens at once. A station picked from the list reuses the last target's digipeater path when
  it is the same station.
  - The engine keeps them (aprs_pkt_stations): the recent 5 in settings_t.pkt_recent (each the AX.25 address's 6
    characters and SSID, 35 bytes and a spare: settings_t 436 -> 472, page 1 full, no third page), saved from
    aprs_ax25_poll outside the lock when a connect (ours or incoming) changes the list; the heard 8 in RAM, noted in
    aprs_rx_frame on a PACKET channel only, our own address left out.
  - Tests: aprsRadioTestPkt (heard, an incoming SABM makes it recent and saved, a restart keeps the recent and
    drops the heard, nothing noted off a PACKET channel), settingsTest layout (472), radioCoreTest's flash cut 512
    (both records 252 + 4 bytes); the simulator (`pkt:stations`).
- Build: flash 69.14%, RAM 93.52% (was 93.24%); no warnings. uiSimPkt --layout at 160x120 reports the Terminal's
  empty-screen line on the gallery's satellite pages (its route reaches the Terminal in the packet build); not
  checked whether that predates this work.
- Screens: docs/screens/p8_*.png (the simulator).
- On the radio, still to check: a connect landing in the list after a restart. (The LED: see 0039 below.)

### 9600CI shaping, busy detect, the rest of the list (2026-12-07, patches 0036-0046, on the radio as build p34)

- **0036 Bench commands** for the transmit waveform investigation (DL_CHIP_SOC_WAVE, DL_CHIP_SOFT_C4), and
  **0037 software Gaussian shaping** for 9600CI: the chip's DMR root-raised-cosine pulse nearly closed the eye at the
  hat. docs/C4FSK-SOFT-SHAPING.md has the cause, the method, eye diagrams and results.
- **0038 Busy detect by the decoder**, as packet TNCs do it: a frame being received, or a preamble seen, within the
  last slot. The FM carrier counts too only with Packet > Link settings > Busy detect "Decoder + carrier". A whole
  clear slot after any busy moment before each p-persistence draw. The decoders count preambles
  (air_framer_preamble_hits, pkt_gfsk pre_hits). The hat does the same from firmware 0.2.2
  (PACKET-HS-7021 docs/KISS.md). With both: 40 of 40 connects first time.
- **0039 TODO items 6-8:**
  - The main menu: 6 APRS, 7 Packet, 8 Tools, 9 Settings. Tools keeps its numbers, apart from APRS (gone) and
    Satellite (now 8).
  - The green LED in every packet mode. FM-path modes: the squelch, as 0033. Baseband modes: the decoders' DCD
    only, held 250 ms (0049; 0039 also lit it at -114 dBm or more, which an antenna's broadband noise reached). Also during an
    APRS-style job's wait for a clear channel.
  - Home on a PACKET channel: "Connected to X" (or Connecting / Disconnecting) while the link is up, else "Heard X
    16s ago" (aprs_pkt_activity), else as before.
  - Checked on the radio in all five modes. A full-deviation C4FSK carrier reads as noise to the FM squelch, even on
    a plain FM channel, so the FM-path modes were checked with the hat at `CDEV4 500`.
- **0040 CONFIG_PKT_BENCH** (default off): 0036's commands, the modulator registers in the register window and the
  software modulator's extra figures are left out of images; the soft shaping switch (DL_CHIP_AIR_SOFT) stays.
  2.3 KB flash and 1.3 KB RAM back. Build: flash 69.54%, RAM 94.22%.
- **0041 9600CI keyed in plain FM** (the default; build p29): the job keys the radio in FM with no sub-tone and the
  software modulator draws the job's symbols itself (hal_afsk_t.c4_start), with no air interface session and no slot
  interrupt. The switch (DL_CHIP_AIR_SOFT, `d.air_soft`) has three settings: "fm", "phy" (0037's version), "chip".
  Host test: aprsRadioTestPkt test_packet_fm_c4. Level spread about halved on the SDR (96 Hz against 183).
- **0042 interrupt profile** (bench only): found what still stalled the modulator.
- **0043 no receiver readings during a burst:** the 25 ms RSSI and noise reads run with interrupts off on the DM-32
  (about 185 + 140 µs); skipped while an FM-keyed burst goes out. Longest stall 197 -> 98 µs.
- Simulated weak signals (SDR captures plus software noise): the FM-keyed path needs about 4 dB less signal than the
  chip's pulse for 1% symbol errors with a wide receiver, about 0.5 dB with a narrow one, and has no error floor.
  docs/C4FSK-SOFT-SHAPING.md has the figures. Build p31: flash 69.65%, RAM 94.29%.
- **0044 + 0045 busy detect while waiting to transmit** (TODO item 9): the receiver stays open through the
  clear-channel wait, and a 2400 Hz tone detector on the modem driver's samples sees a preamble while it lasts (the
  soft modem only emits after a sync). Build p33.
- **0046 4800GI on the software modulator** behind CONFIG_PKT_GFSK_SOFT (off by default): BT 0.5 at ±1.2 kHz, level
  spread 239 -> 117 Hz, bandwidth 6.5 -> 5.2 kHz (docs/C4FSK-SOFT-SHAPING.md). Build p34 (default) / p34gs (switch on).

### Station colors in the Monitor and Terminal (2026-12-09, patch 0071, on the radio as build p75)

User's request: color-code stations as APRS Chat does. The Terminal uses two colors: what we sent (`> text`) in our
accent, the station's replies in its color (the station of the last `*** CONNECTED to CALL` line, else the link's
peer); the link's events dim. The Monitor colors callsigns only, the text stays plain: the source, and on a
connected-mode frame (`<I 00>`, `<RR 21>`, `<SABM 3F>` ...) the destination too, being a station there (a UI frame's
is mostly an APRS tocall such as `APDM32`); ours in our accent. Chat's palette moved to ui_screens.c
(`ui_station_color`, `ui_own_color`, `ui_station_colors`) so a station has the same color on all three screens.
Without colors (a monochrome panel, the night theme) the screens are as before. Screens: p5_terminal_session,
p5_terminal_disconnect, p5_monitor, p8_terminal_line_sent (simulator: `chpkt:2,3 down pkt:term ok 7 1` and so on),
p5_radio_monitor and p5_radio_terminal (radio 1 on p75 in a G3RUH session with the RP2350 node).

### Future: nearby nodes by GPS distance (user note, 2026-12-06; not scheduled)

For reaching mail away from home: the radio has GPS, so it could suggest the nearest packet nodes to connect through,
sorted by distance from its own position. Needs a source of node positions; candidates to evaluate:
- nodes heard on air that also send an APRS position (or an APRS object for the node) on the APRS frequency;
- a node list with positions loaded through the CPS / debug link (a small table in flash), refreshed from a public
  node map when the radio is connected to a computer;
- NET/ROM node broadcasts give callsigns and aliases but no positions, so they only help combined with one of the
  above.
The connect screen (phase 5) and the mail screen (phase 6) would offer "nearest nodes" as a pick list, with distance
and bearing (RadioFoundry already computes those for APRS stations).

## Testing throughout

- Host tests (`tools/docker-run.sh tools/ci.sh`), RadioFoundry host tests on the patched tree (aprsTest, aprsRadioTest,
  radioCoreTest, settingsTest; uiSim screenshots at 240x320 for new screens).
- DM32EMU two-radio runs (`tools/extended.sh emu`) for UI flows and KISS.
- On air: the bench of docs/TURNAROUND.md (the DM-32 against the MMDVM_HS hat and the RP2350 node).

## Suggested order

Phase 0 (measure, cheap switches) -> 1 -> 3 (KISS hold first) -> 2 -> 4 -> 5 -> 6.

## Decisions (user, 2026-12-06)

- **CATS** is out of this plan (removed at the user's request).

- **Room (phase 0):** these can go, in this order, as far as needed: the MMDVM hotspot, the single-frequency
  repeater, satellite tracking, broadcast FM, network services (IP gateway, HTTP, rigctld, APRS-IS, SNMP, mDNS,
  TFTP).
- **Beacons on another frequency (phases 1, 3):** when a beacon is due on the APRS frequency while a packet channel
  on another frequency is selected, retune, send it, and return to the packet channel. Not while a KISS or
  connected-mode session is active: then it is held (phase 3).
- **Packet channels (phase 1):** a new channel type, PACKET, with its own section for the packet mode in the channel
  settings (not an FM channel with a field). The VFO supports it too, switching between modes (FM <-> PACKET, and the
  packet mode), as DM32-dstar's planned D-STAR VFO does (DM32-dstar/docs/ui-and-codeplug.md 7.1).
- **KISS SETHW** can override the channel's packet mode temporarily (until restart or a channel change, as
  NinoTNC's 16-30 numbers do today through `modem_tmp`).
- The plan as written is agreed ("all sounds perfect").
- **DMR is being removed** (user, 2026-12-06): no need to keep DMR interoperability or protect DMR settings (the
  VFO's color code field can carry its packet mode). The packet paths still run on the DMR glue, so phase 0's DMR
  split (the glue separated from the call stack, then `CONFIG_DMR=n`) is now planned, after phase 1.
- **Monitor on a PACKET channel** opens the speaker (to hear a station's signal quality); otherwise PACKET channels
  are silent.
- **Screenshots** of new and changed screens go in docs/screens/ as the work goes (uiSim, 240x320).
- **SETHW override** lasts until a restart or a channel change (confirmed).
- **Connected-mode links (phase 4):** one at a time for now, but built so more can be added later (link state in an
  array of link records, not globals; buffers sized per link).
- **Serial TNC (phase 5):** TNC2-like is enough; it doesn't need to match TNC2 exactly at this stage.
- **Mail (phase 6):** options laid out (our RP2350 node's mailbox, LinBPQ/BPQMail, FBB/JNOS, Winlink, a mailbox on
  the radio). Proposed: a client for the BPQ-style command set, tested first against the RP2350 node, then LinBPQ;
  Winlink and an on-radio mailbox are separate, later decisions. **Chosen (user): BPQ style.**

## Open questions for the user (1-7 answered above, 2026-12-06)

1. Phase 0: which of the hotspot, single-frequency repeater, IP gateway / network services (HTTP, rigctld, APRS-IS,
   SNMP, mDNS, TFTP), satellite tracking and broadcast FM can go?
2. Phase 1: while a packet channel on one frequency is selected and a beacon is due on the APRS frequency, should the
   radio retune briefly to send it (and miss packets meanwhile), skip it, or only beacon on the packet channel's own
   frequency?
3. Phase 1: a packet channel as a new channel kind, or an FM channel with a packet-mode field? (The second keeps the
   channel usable for voice when packet is off.)
4. Phase 1: the mode word: "PACKET" only, or "PACKET" plus the mode where it fits?
5. Phase 4: how many simultaneous connected-mode links (1 is simplest)?
6. Phase 5: does the serial TNC need to be TNC2-compatible for particular software, or is a simple command set
   enough?
7. Phase 6: which BBS first: the RP2350 node's mailbox, LinBPQ, or both?

### DMR voice removed for room (2026-12-09, patch 0073)

User: "I think we could remove the vocoder without making major changes to the DMR stack we need". A new switch
`CONFIG_CODEC_HOST` (RadioFoundry's features.mk; build.sh sets it n) builds without platform/hrc7000/vocoder.c and
gives the stock codec's RAM window (0x43A00..0x58000) to the image: `boards/dm32/memory_nocodec.ld` runs RAM to
0x56000 (RadioFoundry's region 211 -> 280 KB, about 90 KB free at the time) and the runtime stub's load span moves to
the top 8 KB (HRC_STUB_BASE 0x56000; stubtool loads it where stub_region says). The DMR call engine, DMR data, APRS
over DMR and every packet mode stay (the packet modes run on the DMR glue, so CONFIG_DMR=n would be a much larger
job). A DMR channel's PTT is refused with "no codec", as on a radio without the codec merged. PKT_BENCH and NXDN need
the codec host and are refused at build time without it; PKT_DIAG's capture uses the 8 KB stub span instead.
Checked: DM32EMU boot and stub entry; on radio 1 (build p79novoc) a stubtool reflash from the moved stub, all five
tap modes 23/23 against the hat with no link retries, heap 13.2 KB free (low point 11.2 KB), and the FM-audio modes'
bursts decoded by pdn-soundmodem from an SDR recording.
