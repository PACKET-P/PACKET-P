<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# DM32-packet: next work

Open, in the user's order of preference (2026-12-11): 17, 18, 19, 16, 21. Also still to test: 10 (Dire Wolf and a
stock NinoTNC). Done and removed items keep their numbers. Items 1-5 done 2026-12-07 (patches 0031-0035;
docs/CONNECTED-PACKET-PLAN.md "The user's list"). Add items below.

1. *(done, patch 0031)* **Packet menu: link settings in a submenu.** Tools > Packet gets a "Link settings" row (the last one) holding
   FRACK, RETRY, MAXFRAME and PACLEN. Packet drops from 15 rows to 12, numbered by RadioFoundry's rule: 1-9, then 0
   for the 10th row (SSID), the rest unnumbered. The submenu is numbered 1-4.
2. *(done, patch 0032)* **Terminal: any key opens the text editor while connected.** A digit key, or any other key that types in the
   editor, opens it with that press already counted: 4 once opens it with "G" typed. OK still opens an empty
   editor, # still disconnects, Up/Down still scroll and Back still leaves. When disconnected, OK still asks for the
   station.
3. *(done, patch 0033)* **LED: green on receive in PACKET mode.** The LED doesn't light green when the radio receives on a PACKET channel
   or VFO, as it does in FM. Receiving = a carrier on the channel (squelch open), as FM, not only a decoded frame
   (user, 2026-12-07). To find: why the radio core's receive indication doesn't reach the LED while a PACKET channel
   keeps the speaker silent.
4. *(done, patch 0035)* **Terminal: pick a station from recent and heard ones.** OK on a disconnected Terminal opens a list instead of
   going straight to the callsign editor: "Type a callsign..." first (today's editor), then the stations connected
   to last (newest first), then stations heard on the channel (newest first, with how long ago), each shown once.
   OK on one connects. Proposed: up to 5 recent and 8 heard; heard kept in RAM (gone at restart); recent saved with
   the settings (about 50 bytes) so they survive a restart (user: yes, 2026-12-07). The Mail BBS setting picks from
   the same list (user: yes).
5. *(done, patch 0034)* **Packet mode short names: baud + modulation.** Where a mode's name is short (the Quick tiles, the Home strip,
   list values), show the user's style, baud + modulation + I for IL2P: `9600CI` (C4FSK 9600 IL2P), `4800GI` (GFSK 4800 IL2P),
   `3600QI` (QPSK 3600 IL2P), `1200AI` (AFSK 1200 IL2P), `1200A` (AFSK 1200 AX.25). The NinoTNC material in ref/ names modes in full
   ("9600 GFSK IL2Pc", "300 AFSK AX.25"), no compact form, so these are new. The serial terminal's MODE command takes the new names as well as today's.
6. *(done, patch 0039, checked on the radio 2026-12-07; replaced by patch 0113's layout, 2026-12-11: APRS and Packet
   are Settings' first rows, the main menu Frames, Packet Mail, Packet Terminal, APRS Messages, APRS Chat ...)*
   **APRS and Packet in the main menu.** Move APRS and Packet out of Tools into the main menu (the hub), above Tools
   (user, 2026-12-07). Do it with the next rebuild and flash.
7. *(done, patch 0039, checked on the radio in all five modes 2026-12-07)* **LED: green on receive in the baseband modes (9600CI, 4800GI).** Patch 0033 lights it from the FM squelch, but the
   baseband modes let go of the FM receiver (pkt_air_rx_service), so the radio never enters RS_RX there: no green on
   the radio (user, 2026-12-07; TX red works). Find a carrier signal on the baseband path (RSSI, if it keeps
   updating, or the decoder's sync) and light the LED from it. With the next build, alongside item 6.
8. *(done, patch 0039, checked on the radio 2026-12-07)* **Home's activity panel on a PACKET channel.** It says "No activity yet" forever in the baseband modes (the same
   cause as item 7: last_rx_ms is never set). On a PACKET channel show the link instead ("Connected to 2E0SIP-7")
   while one is up, else the last station heard ("Heard 2E0SIP-7 30s ago", from aprs_pkt_stations' heard list), else
   today's text (user, 2026-12-07). With the next build.

9. *(done, patches 0044 and 0045, checked on the radio 2026-12-07)* **Busy detect while waiting to transmit.** A transmit job closes the baseband receive session and puts the board in
   FM for its clear-channel wait (aprs_rf_start), so the decoders' busy detect (patch 0038) only knows what it heard
   before the wait began; during the wait only the FM carrier (with "Decoder + carrier") or the job's own slot timing
   can hold it off. Found 2026-12-07 while doing patch 0041; not yet looked into.

   Fix: the receiver stays open through the wait when it already listens on the job's frequency (the optional carrier
   is then the signal strength, -114 dBm), and the board changes over at keyup (0044). The real gap was the decoder:
   the soft modem emits nothing before a sync, so the framer saw only a preamble's last 30 symbols; a 2400 Hz tone
   detector on the provider's samples now counts the preamble every 10 ms (air_rx_counts_t.idle_tone, 0045). Against
   the hat with a 2.5 s preamble, the radio held its frame until the hat finished in 16 of 16 tries.

10. *(done, patch 0062 (made as 0061 on branch g3ruh); on air against the hat 10/10, 2026-12-09; still to check
    against Dire Wolf and a stock NinoTNC)* **9600 GFSK AX.25 (G3RUH, NinoTNC
    mode 0, pdn-soundmodem's fsk9600, "9600G")** (user, 2026-12-08). The modulation is mode 2's (9600 baud, BT 0.5,
    +-3 kHz: the 24 kHz receive copy and the FM-keyed modulator, patch 0052); what it adds is the framing: AX.25 HDLC,
    NRZI and the x¹⁷+x¹²+1 scrambler (src/pkt/pkt_g3ruh.c, on RadioFoundry's hdlc.c). Transmit: a TXDELAY of flags
    (at least 8), each frame and 2 flags, 4 at the end, NRZI, scrambled, as 2-level symbols to the FM-keyed modulator.
    Receive: pkt_gfsk's 9600 slicer hands bits to a descrambler and RadioFoundry's HDLC decoder (a bit sink kept in
    pkt_gfsk_rx_t's IL2P space: no RAM); two flags in a row count as a preamble for DCD and hold the clock steady.
    SETHW 0 and 16 reach it; the radio holds it as mode 15 (its records use 0 for "none"). Simulation: pdn-soundmodem's
    MultiDecode reads our bursts through test_air's channel model 10/10 down to 9.5 dB (9/10 at 8 dB); our receiver
    reads pdn's mode 0 samples 10/10 and its demo 1/1, 10/10 with noise down to about 17.5 dB on its peak; test_air's
    ladder 10/10 to 14 dB, 7/10 at 11.5 (mode 2's IL2P, with RS, still 10/10 there). CPU on the CK803S (QEMU,
    tests/csky/run.sh): about 674 instructions a 24 kHz sample listening, 683 receiving, the same as 9600GI's 684 / 682.
    RAM +112 B, flash +824 B. Found on the way: RadioFoundry's HDLC decoder dropped 15-byte frames (U and S frames
    have no PID), so connected mode's UA, RR, DISC without digipeaters never decoded on AFSK 1200 either; 0061 fixes
    HDLC_FRAME_MIN (aprsTest checks it).
    On air against the hat's mode 0 (2026-12-09, SDR-recorded and decoded): sessions needed retries for three
    reasons, all fixed. The radio's receiver closes at each transmission's end and opened again only on a later
    poll, so a link frame queued in between waited in FM (no carrier sense on a PACKET channel) and keyed over the
    hat: patch 0070 opens it for the job (debug keys pkt.csma_*). The hat treated a G3RUH flag preamble as a clear
    channel (hat 0.2.5) and noise as busy 43 % of the time, holding its frames 20-25 s (hat 0.2.6). Now 10/10
    replies, median 1.9 s, no link retries. Still to check: Dire Wolf and a stock NinoTNC; the hat once went deaf for
    about 13 s until its next transmission (ADF7021 AFC suspected, PACKET-HS-7021 docs/PLAN.md).
11. *(removed by the user, 2026-12-11)* Framing chosen separately from the modulation.
12. *(done, patch 0055, 2026-12-08)* **19.2K C4FSK IL2Pc (NinoTNC mode 1) on the DM-32 ("19200CI").** Transmit: the
    FM-keyed soft modulator at 9600 symbols/s, BT 0.6, 3.3 kHz outer (the bias DAC's ceiling). Receive: the soft modem
    cost too much CPU at 9600 symbols/s, so pkt_gfsk got a 4-level mode on the 24 kHz copy: each level tracked from
    its decisions and a 3-tap symbol equalizer (the neighbours leak about 0.095 each: without it long frames failed).
    On air vs the hat: 30/30 connected-mode replies, no link retries, the hat at 5.0, 4.3 and 3.3 kHz outer (5 kHz
    clips the copy a little but decodes). Since patch 0164 (2026-12-24) a second
    modulator beside the bias sends NinoTNC's 5 kHz at 70 cm and about 2.6 kHz at 2 m: a hat set to `RXDEV19 3300`
    wants 5000 again. pdn-soundmodem decodes both; a stock NinoTNC not tried.
13. *(removed from the firmware, 2026-12-08)* **OFDM-FM (pdn-soundmodem's ofdm-fm-6k-fast).** Built and proven
    radio to radio (patch 0056: one way 11/11 each direction, connected mode 10/10 round trips, listening about 10 %
    CPU), then taken out at the user's request (reverts of be90cb8 and 292cd85; the code stays in git history). The
    adaptive M0LTE.OfdmFm LDPC experiment is on branch `ofdm-experiment` (docs/ADAPTIVE-OFDM-LDPC.md there): only QPSK
    could decode in real time on this CPU.
14. *(done; on the radio p76: 9600GI 30.5 -> 8.3 %, 9600G 33.8 -> 11.2 %, 19200CI 47.0 -> 14.4 %, 4800GI 15.8 ->
    8.0 %; branch adaptive-eq: the G3RUH loss on a hot tap fixed, an adaptive 4-level equalizer, 9600CI on the tap by
    default, docs/ADAPTIVE-EQ.md)* **The FSK tap receivers' CPU.**
    pkt_gfsk now filters only at the symbol instants (and half a symbol back where the symbol moved, for Gardner's
    timing), pkt_qpsk's design: CK803S instructions a sample listening 9600GI 682 -> 120, 9600G 672 -> 129, 19200CI
    814 -> 186, 4800GI 817 -> 158; decode ladders 1-2 dB better; RAM +360 B, flash +772 B (docs/FSK-RX-CPU.md).
    9600CI on the tap (patch 0072, CONFIG_PKT_C4_TAP, off): 257 against the soft modem's 2092, but needs an adaptive
    equalizer first. Before: by the idle loop's rate against a monitor-on baseline (2026-12-08, p57, after
    patch 0057's clock fix; the earlier 68-75 % for 9600CI was the stuck 24 kHz divider feeding the soft modem three
    times the samples): listening costs about 43 % in 19200CI, 37 % in 9600GI, 28 % in 9600CI (the soft modem at 8 kHz)
    and 15 % in 4800GI. pkt_gfsk at 24 kHz takes about 2100 cycles an input sample even from SRAM at -O2 with
    contiguous taps (the CPU manages about one instruction in 4-5 cycles here). Cheap FSK receive needs fewer
    operations a sample: timing recovery at the symbol instants only (interpolate there, a Gardner-style detector) instead of 4 filtered points a sample.

15. *(removed by the user, 2026-12-11)* Packet detector: record a burst, then try every decoder.
16. **NET/ROM and INP3 node** (user, 2026-12-09; not immediately). Notes, M0LTE's code, RAM estimates and options in
    docs/NETROM-PLAN.md.
17. *(done, patch 0115, 2026-12-11; branch side-keys)* **APRS mode on a side key** (user, 2026-12-11). Settings >
    Keys offers APRS mode (Off <-> Hold), Frames, Packet Mail, Packet Terminal, APRS Messages, APRS Chat, Send APRS
    Beacon and Packet Monitor (functions 200-207, docs/spec/ui.md 3.1). The plan was: Settings > Keys gets an
    "APRS mode" function, so a side key turns it Off <-> Hold in one press. Needs a key function in `core/input/keyassign` (its settings field and
    the codeplug's), the key menu's rows and translations. For now APRS mode is quick settings tile 9 (`*` 9: Off,
    Hold, Scan; patch 0114), and APRS Chat turns it to Hold when opened.
18. *(done, patch 0116, 2026-12-11; branch power-off-disc; not yet tried on the radio)* **A clean disconnect at
    power-off** (user, 2026-12-10). A connected link (Frames, Mail, Terminal) sends DISC
    before the power latch drops, instead of leaving the node to time it out (minutes of T1 retries; WPS shows us
    online until then). The DM-32's knob is read on a GPIO and `power_off()` (core/app/app.c) already waits up to 3 s
    (`POWER_OFF_DEREG_MS`) for DMR's ARS deregistration: a step of its own beside that, let go at the UA or after about
    2 s. Details in docs/WHATSPAC-PLAN.md, "Later".
19. **Rename WhatsPac to Frames in the code** (user, 2026-12-11). Users see "Frames" since patch 0112; files, config,
    settings fields, translation keys, screen names, the debug command and the uiSim words still say WhatsPac / WPS.
    The list is in docs/WHATSPAC-PLAN.md, "The name: Frames". The protocol layer (`pkt_wps*`) may keep its name.
20. *(done 2026-12-11: p7_*, the Packet settings and Tools shots, terminal_command_help, chat_aprs_page from
    uiSimPkt; the serial client's renders again; p7_packet_link_settings now from the simulator; the other radio
    captures show screens 0113 didn't change)* **Screenshots out of date** (2026-12-11). `docs/screens/p7_*` show
    the menus before patch 0113 (APRS 6, Packet 7)
    and the name WhatsPac; the serial chat client's renders (build/cterm-renders) predate Home, the numbered status bar
    and FRAMES. Render them again from uiSimPkt.
21. **Translation check** (`tools/i18n.py --check`, 2026-12-11). It fails on: Chinese glyphs missing from the radio's
    font (邮 "Mail", 终 "Terminal", and others: 链, 私, 早, 序; `tools/cjkfont.py` needs an outline font whose license
    allows embedding); "{Request acknowledgment|Request ack}" translated without its alternates (es, fr, it, zh); and
    spacing: fr ": put in order" (patch 0110) and zh "Chat: ". CI doesn't run the check, so none of it fails a build.
22. *(done, patch 0136, branch kiss-any-callsign; not tried on a radio)* **Drop the matching-callsign limit on host (KISS) frames** (user, 2026-12-15). On a PACKET channel
    `aprs_host_frame()` accepts a host frame only if its source base callsign (any SSID) equals the radio's own
    (`strcmp(f.src.call, aprs_s.me.call)`); anything else is counted in `aprs.host_dropped` and never sent. Found when
    frames-ota connected through the radio as G0ABC while the radio was M9RLD-1: every frame was dropped and nothing
    went on air. Patch 0136 removes the rule on PACKET channels only (the APRS channel's host path keeps it, with its rate
    limit): a KISS client may send frames from any callsign (a TNC does not police the source; the licensee is
    responsible). Still to check the digipeater, iGate and APRS chat rules that rely on it (own-message
    drop in docs/APRS-CHAT-PLAN.md).
23. *(done, patch 0137, branch kiss-any-callsign)* **The APRS callsign comes from the radio's callsign** (user, 2026-12-15). Today `aprs.call` is the first word of
    the radio name (the debug link's RAM-only test call, else Settings > My radio's radio name, else the codeplug's
    radio name; docs/spec/aprs.md 98) and the APRS settings point the user at QDMR. Found: it already is the radio name (aprs_ax25_identity), set in Settings > Callsign & name; only the "no callsign"
    text wrongly said qdmr, now fixed (0137), as is aprs.md 3. The original ask was: make the radio's own callsign the
    one source, so a user sets it in one place (the radio's menu) and APRS, Packet and KISS all follow it, and the
    debug link's `aprs call` is no longer the only quick way to change it.

Patch 0039 notes (the main menu has changed since: patch 0113, docs/WHATSPAC-PLAN.md). Main menu then: 1-5 as before, 6 APRS, 7 Packet, 8 Tools, 9 Settings; Tools keeps its numbers apart from APRS
(gone) and Satellite (now 8). Green LED: the FM-path modes (3600QI, 1200AI, 1200A) from the FM squelch as before; the
baseband modes from the decoders' DCD, held 250 ms (0039 also used the signal strength, -114 dBm or more; with an
antenna two radios read -103 to -107 dBm of broadband noise on 438.800 and the LED stayed on, so 0049 made it DCD
only, as CSMA judges it); an APRS-style job's wait for a clear channel too. Testing note: a full-deviation C4FSK carrier reads as
noise to the FM squelch (even on a plain FM channel), so the FM-path modes were checked with the hat's DEV4 at 500 Hz.
Home: "Connecting to / Connected to / Disconnecting from X" while the link is up, else "Heard X 16s ago".
24. *(done, patch 0159)* **The host connections out of Packet** (user,
    2026-12-18, long term). What the radio offers a phone or computer shouldn't sit in the Packet settings. USB serial
    (KISS, Terminal, Off) is now Settings > Connections > USB serial, the first row, out of Settings > Packet; its
    storage didn't move (aprs_cfg_t's kiss / pkt_term). Bluetooth (Off, KISS, Terminal; DM-36,
    docs/BLUETOOTH.md) sits beside it.
