<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# WhatsPac on the radio: plan

Status (2026-12-10): phases 1 and 2 done (captures; the portable core with host and LinBPQ interop tests), not yet
in the firmware. The rest is plan.

## The name: Frames

Users see the feature as **Frames** (user, 2026-12-11; patch 0112): the radio's menu, screens, toasts and banners,
the translations, the serial client (`FRAMES` at the TNC prompt, "Frames: Online" on its status bar) and the debug
tool's help. "WhatsPac" stays the name of the protocol and "WPS" of the server program, so texts like "No answer from
WPS" keep it, as do these developer docs.

**To do: rename the code.** Still named for WhatsPac: `ui_whatspac.c`, `ui_wps.[ch]`, `src/pkt/pkt_wps*` and
`pkt_wpschat*` (the protocol layer may keep its name), `CONFIG_PKT_WPS`, `settings_t.wps_*`, the `WPS_*` translation
keys (rename with `tools/i18n.py --rename`), the screen names `wps`/`wps-settings`, `DL_CMD_WPS` and
`rfoundry_debug.py wps`, `PKT_TERM_CHAT_WPS`, the uiSim words `pkt:wps*`, and this file's name. The settings field
names can change freely; their layout can't.

## Goal

The DM-32 can chat on WhatsPac by itself, with no PC or app. It connects over its own AX.25 connected-mode link to a
node that hosts WPS. It shows direct messages and channel posts, lets the user reply, and shows who is online.

## What WhatsPac is

- **WPS** (github.com/k-ahn2/wps, MIT) is the server. It's a Python service that a BPQ or XRouter node publishes as an
  `APPLICATION`. It provides direct messages, themed channels, presence, edits, emoji reactions, avatars and
  delivery receipts.
- **Clients** connect to the node and speak the WPS protocol, which is JSON lines. They include:
  - **Frames** (frames.oarc.uk), the web client. We couldn't read its site from here: the fetch was refused over a
    self-signed certificate.
  - **whatspyc** (allthefurlongs/whatspyc), a Python terminal client.
  - **Pacord** (kghunt/pacord), a Node and React client.
- **"WhatsPac in BPQ":** as far as the references show, BPQ hosts WPS rather than containing a client. The one
  BPQ-side client is whatspyc's `--nodecmd` mode. A sysop runs it behind a BPQ `APPLICATION ... WHATSPAC` line, and a
  user connected to the node types `WHATSPAC` to get a plain line UI. We haven't checked the BPQ source itself.

## The protocol, as far as a client needs it

These notes come from the WPS docs (docs/protocol/*.md at 5fd2305, 2026-11-08) and whatspyc's codec.

**Session**
1. Open an AX.25 link to the node.
2. Send the application command, e.g. `WPS`. A node that publishes WPS under its own callsign or alias can be
   connected to directly instead.
3. The node opens TCP to WPS and passes our callsign as the first line. WPS strips the SSID: the user is always the
   base callsign.
4. Send a type `c` object. WPS answers with its own `c` (new message and post counts, plus the welcome and version
   flags). It then sends everything since our timestamps, oldest first:
   - `mb` (messages, 4 per batch), `memb`, `medb`;
   - per channel, `cpb` (posts, 4 per batch) or `pch` (channel paused: too many posts);
   - `cpemb`, `cpedb`, `he` (names and last-seen times), `o` (online users), and `chl` if our channel list is out of
     date.
   - Clients treat the sequence as finished when the link goes quiet for a few seconds.
5. After that, WPS pushes `m` and `cp` in real time, and `uc`/`ud` as users come and go.

**Framing**
- One JSON object per line. We send with `\r\n`; the server may end its lines with a bare `\r`.
- The first line that isn't JSON makes WPS reply with a human message and disconnect.
- Any frame that fails to decode is fatal: WPS disconnects.

**Compression (server to client)**
- When it's shorter, the server sends `0xC3 0x80` + base64(zlib(json)) + `0xC3 0x80`. So the radio needs zlib inflate
  and base64 decode.
- Client to server uses different delimiter bytes. WPS decodes what it receives as UTF-8, then looks for the two
  characters `chr(195) + chr(128)` (wps.py:445, state.py:110). On the wire that's the 4-byte sequence `C3 83 C2 80`.
  If a client sends the server's own `C3 80`, it decodes to "À", the check fails, the JSON parse fails, and WPS
  disconnects.
- **The radio sends plain JSON by default** (changed from "do what whatspyc does" after phase 2):
  - whatspyc sends `C3 83 C2 80` + base64(zlib(json)) + `C3 83 C2 80` + `\r\n` when that is shorter. The radio can
    too (`pkt_wps_t.compress`), but it's off.
  - Why: WPS decodes each socket read as UTF-8 by itself (wps.py:356) and drops the link on any error. A node hands
    WPS each AX.25 I-frame as one read, so an I-frame boundary inside `C3|83` or `C2|80` drops the link. Measured:
    `tests/wps_split.py` sends a compressed frame whole (answered), split in its base64 (answered), and split after
    the closing delimiter's C3 (link dropped).
  - At PACLEN 128 a boundary falls on one of the four bad offsets about 3 % of the time. In the first interop run a
    compressed long message hit one and WPS disconnected. whatspyc's frames run the same risk once they cross an
    AX.25 hop; this is worth reporting to WPS (decode after splitting lines, or decode with errors ignored).
  - What plain costs: the connect object, 550 B instead of 246 B with 6 channels (two more I-frames, once a
    session). Everything else is near even or smaller plain.
  - When receiving, it accepts `C3 80`, and also `C0` and the 4-byte form in case something in between changed
    them. WPS compresses its channel list, batches and `he` (11 of 35 frames captured).
- **Sizes**, as measured with Python's zlib (`plain / level 9 / fixed Huffman only`, in bytes):

  | Frame | Plain | Level 9 | Fixed Huffman |
  |---|---|---|---|
  | short DM | 87 | 118 | 118 |
  | short post | 87 | 126 | 126 |
  | connect with 6 channels | 550 | 234 | 246 |
  | 200-character DM | 245 | 154 | 154 |

  - Short frames go plain.
  - The connect frame is the big saving.
  - A fixed-Huffman-only encoder comes within 5% of level 9.
- **ASCII only.** Outgoing JSON is pure ASCII, with non-ASCII written as `\uXXXX`, as Python's `json.dumps` does by
  default.
  - WPS decodes each socket read as UTF-8 on its own (wps.py:356), so a multi-byte character split across two AX.25
    frames drops the link (measured with the delimiter: above). ASCII avoids it.

**Message types the radio needs**

| Direction | Type | Use |
|---|---|---|
| to WPS | `c` | Connect: `n` (name), `c` (call), `lm`/`le`/`led` (s), `lhts`, `lcts` (ms), `v`, `a` (3-letter app code), `cc[]` with `cid`, `lp`/`le`/`led` (ms) |
| to WPS | `m` | DM: `fc`, `tc`, `m`, `ts` (s), optional `r` (reply id). `_id` is optional: the server makes `{ts}-{fc}` |
| from WPS | `mr` | Delivery receipt for `m` and `med`, by `_id` |
| to WPS | `cp` | Channel post: `cid`, `fc`, `ts` (ms), `p`, optional `rts`/`rfc` (reply) |
| from WPS | `cpr` | Post receipt: `ts`, `dts` (server time, ms) |
| from WPS | `m`, `mb`, `cp`, `cpb` | Incoming DMs and posts, live or in batches (`md`/`m` meta: total and count so far) |
| to WPS | `cs` | Subscribe or unsubscribe (`s`, `cid`, `lcp`); the reply carries `pc`, the posts waiting |
| to WPS | `cpb` / `cu` | Fetch the last `pc` posts of a channel / unpause a channel (`lts` or `pc`) |
| both | `chl` | Channel list (`cg` groups, `c` channels: `cid`, `cn`, `cd`); `co: 1` asks for the count only |
| from WPS | `o`, `uc`, `ud` | Who's online |
| both | `he`, `ue` | Names and last seen; whether a callsign is registered |
| both | `k` | Keep-alive (echoed) |

**Later or never**
- Edits (`med`, `cped`) and emoji (`mem`, `cpem`, plus the batches): received and stored from phase 2. Sending them
  is later.
- Avatars (`a`, `ae`): never. We never ask for them, so the server never sends them.
- Pairing (`p`) and stats (`s`): not needed.

**Timestamps**
- The client stamps every message (seconds) and post (milliseconds), and the server keeps those stamps for ordering.
- The connect baseline is the newest stamp we hold. So the radio needs both of these:
  - wall-clock time;
  - a few persisted timestamps.

## Constraints on the radio

- **Clock.** The firmware has uptime only. DM32/RTC-PLAN.md (plan only) adds RTC + GPS time. Until it lands, we have
  two other sources:
  - GPS time, which nmea.c already parses, when the radio has a fix or RMC;
  - time learnt from WPS. Right after `c`, send `ue` for our own callsign. Its `ls` is our `last_connected`, which is
    the server's "now" to within a second.
  - The radio keeps that as an offset from uptime for the session.
  - With no time at all, we refuse to send rather than stamp 1970.
- **RAM.**
  - **Room.** About 26 KB was free after phase 0 of the connected-packet plan, less since. Measure first.
  - **Session buffers.** They exist only while a WPS session is open, in a union with mail's buffers (one session at
    a time). `pkt_wps_t` is about 10 KB as written:
    - RX line 2 KB (the largest seen: 972 B, the compressed channel list);
    - inflate output 4 KB (the largest seen: 1682 B, the channel list with 15 channels; a `new_browser` message batch
      1589 B);
    - sending: JSON 768 B, compressed 768 B, framed 1 KB, the compressor's table 2.5 KB. With compression off for
      good, the last three can go (about 4.3 KB).
  - **Stack.** tinf keeps its decoder state on the caller's stack: `tinf_uncompress` takes 1.6 KB on the C-SKY
    (-fstack-usage). Run it on a task with room, or move its state into the session (a two-line change to tinf).
  - **Oversized frames.** A frame bigger than its buffer is dropped with a note, never half-parsed. The biggest
    expected frames are `chl` and a 4-post `cpb`. Size the buffers from real captures (phase 1).
  - **History.** Kept in a RAM ring: about 40 entries of about 120 bytes of text each, roughly 5 KB.
- **Flash.**
  - Measured with csky-elf-gcc -Os: 13.4 KB in all. pkt_wps 7.0 KB, pkt_json 3.2 KB, inflate 2.1 KB (tinf), deflate
    1.1 KB. No snprintf.
- **Persistence.**
  - **Baseline.** Without stored timestamps, every connect is a "new browser": the last 10 messages from every
    correspondent plus every user's `he`. That's slow at 1200 baud. So settings keep a small baseline:
    - `lm`/`le`/`led`, `lhts`, `lcts`;
    - up to 8 channels × (`cid`, `lp`, `le`, `led`);
    - about 120 bytes in all.
  - **Messages.** Keeping message text across power-off needs a flash area for a log. That's an open question below.
- **Font.** The UI font has no emoji. `src/pkt/pkt_emoji.c` turns a handful into emoticons as messages come in
  (`:)` `:D` `:P` `:(` `:O` `;)` `:'(` `:|` `XD` `<3` `(y)`, with close relatives such as 😊 → `:)`), any other emoji into
  `:?`, and drops the modifiers (variation selectors, skin tones, joiners). Going out, those emoticons typed on their
  own (and `:p` `:o` `:-)` `:-D` `:-(` `;-)`) are sent as the emoji, so WPS's web and app users see them; the radio
  keeps what was typed. Reactions will use the same table.
- **Airtime.** A connect after a long absence can be several KB. Keep the default channel backfill small: at most 10
  posts per channel, and `pch` paused channels are left for the user to fetch.

## Design

**Portable core: `src/pkt/pkt_wps.[ch]`**
- Host-tested, no RadioFoundry dependencies, the same pattern as pkt_mail and pkt_term. It provides:
  - the session state machine: connect, hops, app command, `c`, sync, live, leaving;
  - line splitting (`\r` or `\r\n`); compressed frame detection; base64 + inflate; JSON scanning;
  - typed callbacks: dm, post, receipt, online, channel list, counts, paused channel, error;
  - outgoing builders for `c`, `m`, `cp`, `cs`, `cpb`, `cu`, `chl`, `ue`, `k`.
- The caller supplies ops (write, now_ms, wall_ms or none, note), like `pkt_term`.

**Libraries, recorded in docs/BORROWED.md**
- `src/pkt/tinf/` (tinf by Jørgen Ibsen, zlib licence), with an output limit.
- Deflate, either uzlib's compressor (zlib licence) or our own: LZ77 plus fixed Huffman codes, with a zlib header and
  Adler-32.
  - The radio sends the compressed form only when it's shorter, as whatspyc does.
  - The output is checked by inflating it again in the host tests, and Python's zlib must accept it.
- `src/pkt/pkt_json.[ch]` (our own): a jsmn-style token scanner over a mutable buffer, with unescape in place,
  including `\uXXXX` to UTF-8.

**Glue: `core/aprs/aprs_wps.c` (CONFIG_PKT_WPS)**
- It drives the existing L2 link (aprs_ax25.c), the way mail does.
- It keeps the RAM history ring and unread counts, and saves the persisted baseline:
  - on a clean leave;
  - on a timer after changes, at most every 10 minutes.
- It answers a keep-alive interval setting (off by default; BPQ's idle timeout is usually 15 min or more).

**UI: Menu > Packet > WhatsPac (ui_packet.c)**
Agreed with the user 2026-12-10. The mock-ups, drawn with the radio's fonts at 240x320 (not firmware):
- [wps_mock_1_chats](screens/wps_mock_1_chats.png)
- [wps_mock_2_channel](screens/wps_mock_2_channel.png)
- [wps_mock_3_dm](screens/wps_mock_3_dm.png)
- [wps_mock_4_more](screens/wps_mock_4_more.png)
- [wps_mock_5_toast](screens/wps_mock_5_toast.png)

**Keys**

| Key | Chats list | Chat |
|---|---|---|
| OK | open the chat | open the editor (TEXT_WPS prefix: "Message" or "Post") |
| 0-9 | — | open the editor with that key typed, as the Terminal does |
| Up / Down | move | scroll the history (it opens at the newest) |
| Left / Right | jump between the Channels and Messages headings | previous / next chat, in list order, wrapping |
| `#` | More menu | More menu |
| Back | leave (the session stays up) | back to the chats list |
| Long OK | next chat with unread messages ("No new messages" if none) | free (later: pick a message) |

Long Left and long Right are left alone: they're the assignable side functions USER_1 and USER_4.

**Screens**
- **Chats list.**
  - The station line: "GB7PKT via 438.800", or "Connecting", "Syncing 12/27"; and the online count.
  - Channels in subscription order, then DMs, newest first.
  - Each row: an unread badge and the time of the last message. DMs show the callsign in its station color (patch
    0071) and the name from `he`.
- **Chat.**
  - Title: ◀ name ▶ and the position ("3/6"). The arrow gets a dot when the chat beside it has unread messages.
  - Each message is a callsign line in its station color, with the time on the right ("14:02", "Mon 19:20"), then the
    text wrapped and indented below.
  - Our own messages show a dot until `mr`/`cpr` arrives, then a ✓.
  - Reactions are a small text tag ("+1 2", "<3").
- **More (`#`).** A numbered pop-up:
  1. New message: type a callsign, or pick a heard station.
  2. Channels: the `chl` list with subscribed ones marked. OK subscribes or unsubscribes; subscribing asks how many
     posts to fetch (0/5/10).
  3. Who's online.
  4. Next unread.
  5. Leave.
- **In the background.** Leaving WhatsPac keeps the session up:
  - a "WP n" unread marker shows in the status bar;
  - a new DM pops up a toast with the sender's color and the first lines of the message, on any screen;
  - Packet > WhatsPac reopens the list.
  - The session ends on More > Leave, when the link drops, or after an idle timeout.
- **Later.** Long OK highlights one message, Up/Down moves the highlight, and OK acts on it: reply, react, edit.
- **Settings (Packet > WhatsPac settings):**
  - the WPS station (node call + via path, picked from the station list like Mail BBS);
  - Then connect (patch 0108): a command sent at that node to reach WPS's node, such as `C SIPBPQ`. A bare node
    name, `SIPBPQ`, sends `C SIPBPQ`. The client waits for the node's "Connected to", then sends the application
    command at the next node's prompt. A "Failure", "Busy", "Unknown command" or similar line (BPQ's and the
    pico-node's words), or no answer within 60 s, ends the session and shows the node's words;
  - the application command (default `WPS`, blank for a direct connect);
  - the display name sent as `n`;
  - keep-alive;
  - the app code. We have to ask the WPS author for a 3-letter code; until then, omit `a`.

## Phases

1. **Captures and fixtures. Done 2026-12-10.**
   - `tests/wps_capture.py` runs WPS (`WPS_DIR`, at 5fd2305; `tests/wps/env.json`, `channels.json`, a stub for
     `requests`) and talks to its TCP port as T3EST and M8ABC.
   - It saves what WPS sent T3EST, raw, in `tests/wps/fixtures/*.bin`: first connect, the channel list, the
     self-enquiry, presence, live DMs and posts, receipts, keep-alive, reconnect (a paused channel, message batches),
     unpause (post batches), subscribe, post batch, new browser.
   - Largest: JSON 1682 B (`chl`), on the wire 972 B (compressed).
   - Found on the way:
     - WPS sends the channel list on every connect with `lcts` 0, so the client keeps `lcts`.
     - But the names live in RAM only, and WPS sends none while the kept `lcts` is current: after a power-on the radio
       had no channel names (seen on air, 2026-12-11). With an empty directory the login now sends `lcts` 0, so the
       list comes once per power-on. Keeping the names in flash was weighed and left out: in `settings_t` it takes
       two more pages on every settings save; the codeplug's keyed sector is replaced by a CPS write.
     - Our own messages come back in `mb` batches.
     - A channel left out of `cc` gets no catch-up.
     - `pch` counts our own post.
2. **Core, host-tested. Done 2026-12-10.**
   - `src/pkt/pkt_json.[ch]` (our own: in place, no token table), `pkt_deflate.[ch]` (our own: LZ77 with hash chains,
     lazy matching, fixed Huffman; 177 B for the 6-channel connect object, the same as zlib's fixed-Huffman), tinf
     1.2.1 (`tinf.h`, `tinflate_c.h` through `pkt_inflate.c`, `tinfzlib.c`, `tinf_adler32.c`), and
     `pkt_wps.[ch]`: session states, framing, every type above decoded to events, the baseline kept up to date as
     frames come in, and builders for everything we send.
   - `tests/test_wps.c` (`make -C tests test`): 266 checks.
   - `make -C tests interop-wps` (`tests/wps_bpq.py`, `tests/bpq/wps/bpq32.cfg`: `APPLICATION 1,WPS,C 2 HOST 0 TRANS`
     on a telnet port's CMDPORT): 20/20 through LinBPQ.
     - It logs in through the node (CTEXT, "WPS", "*** Connected to WPS") and gets the channel list.
     - WPS's time comes from the self-enquiry, to within 1 s.
     - It subscribes, posts and gets the receipt; a DM with characters past ASCII to itself comes back unchanged; a
       430-byte DM goes plain.
     - It leaves, then reconnects with the baseline: nothing new comes back. A compressed connect object made by our
       compressor is taken, where the I-frame boundaries fell clear of the delimiters.
   - `tests/wps_split.py` shows the delimiter split (above).
3. **Room. Done 2026-12-10.** `CONFIG_PKT_WPS` (needs PKT and CLOCK; on in tools/build-image.sh). Without it the
   image is 548,392 B flash and 185,016 B RAM of 880 KB / 280 KB; with it 577,352 B and 206,088 B: +28.9 KB flash,
   +20.6 KB RAM (the session's buffers about 10 KB, the history ring 7 KB, the chats and directory 2 KB). RAM is not short (about
   95 KB free), so no union with mail: the two can't run at once anyway (one link), and keeping them apart keeps both
   simple.
4. **Glue and the time source. Done 2026-12-10 (patch 0105).**
   - `src/pkt/pkt_wpschat.[ch]` (portable, `tests/test_wpschat.c`, 34 checks): the session plus its chats (subscribed
     channels, then correspondents newest first), unread counts, a 40-entry history ring with our receipts, who's
     online, the channel directory; sends stamped from the clock (refused with none); WPS's time to the clock; the
     baseline kept at a clean close, when the link goes, and at most every 10 minutes; keep-alives.
   - `core/ui/ui_wps.c`: on the UI task like mail (not `core/aprs`: mail's pattern), but kept open off screen; a live
     message from someone is a toast. The baseline (lm, lhts, lcts, each channel's lp: 100 bytes) and the station are in `settings_t` (`wps_*`,
     696 bytes, still three pages).
     `ui_svc_pkt_send_bytes` puts a frame on the link whole (`send_raw` cuts at 129 bytes).
   - Debug link `DL_CMD_WPS` (get, open, close, send, subscribe, history) and `rfoundry_debug.py wps`.
   - `emu/wps_e2e.py` (`tools/extended.sh wps-e2e`): the image in dm32dual, radio B LinBPQ's TNC, a real WPS behind
     the node; radio A's session to live, a DM and a post acknowledged.
5. **UI. Done 2026-12-11 (patch 0106).** `core/ui/ui_whatspac.c`: Packet > WhatsPac (row 4; no station yet: its
   settings first), the chats list, a chat, More, Channels, Who's online, WhatsPac settings, as the mock-ups. One change
   from the plan: **long Back stays Home and long # the talk target picker**, as on every screen (ui_app.c's global
   keys), so the next unread chat is long OK on the list, or More > Next unread. The simulator's WPS stand-in
   (`pkt:wps`, a real chat session fed canned WPS lines; `pkt:wpsset` the station only) drives `run-packet-ui`'s
   WhatsPac script in CI. Screens: docs/screens/p7_wps_*.png and p7_packet_menu_wps.png. Translated into es, fr, it,
   zh. Correspondents get the names WPS sent before their chat existed (a 16-name cache in the chat layer).
6. **On air.**
   - The test station: LinBPQ + WPS where the mail BBS (2E0SIP-1) runs.
   - Radio as 2E0SIP-n, 438.800, 1200A or 9600CI. Connect, sync, send a DM to a whatspyc user and back, post, receive
     a live post, leave.
   - Then, with the sysop's OK, a real WPS node.
   - Done since, from the first on-air tries (2026-12-11):
     - **Then connect** (patch 0108): WPS through a node that doesn't run it, as above.
     - **Banners** (patch 0109): a WhatsPac message gets a banner like an APRS message's, in its own color (violet;
       APRS messages orange, APRS Chat green, DMR the highlight); # opens its chat.
     - **Sound** (patch 0110): WhatsPac settings > Sound, All (the default), Direct only or Off. WhatsPac's own, not
       the radio's message tone; it also sounds for the chat on screen.
     - **Time order**: a chat's messages are shown by their stamps. One that arrives after a newer one (a slower
       path) goes in its place; if its chat is on screen, a toast says "Earlier message from X: put in order", as it
       lands above the newest where it could be missed. The display can't invert, so no flash.
7. **Later.** Reactions (send), edits, replies, message text kept in flash, and nearest-node suggestions from GPS
   (connected-packet plan, mail section).
   - **A clean disconnect at power-off.** Switching the radio off mid-session leaves the node to time the link out
     (minutes of T1 retries, and WPS shows us online until then). The DM-32's knob doesn't cut the supply: the
     firmware sees it on a GPIO and holds the power latch until `power_off()` (core/app/app.c) lets go, which already
     waits up to 3 s (`POWER_OFF_DEREG_MS`) for DMR's ARS deregistration to go out. A connected link (WhatsPac, Mail,
     Terminal) could do the same: send DISC, and let go at the UA or after about 2 s, before the latch drops. Its
     own `RREQ_POWER_OFF` step beside the deregistration, so it works for any connected session, not just
     WhatsPac's. Not possible on a radio whose switch cuts the supply directly; a flat battery's cut-off (5.5 V) goes
     the same way as the knob.

**A zero-code option now.** The radio's Terminal, from patch 0098, can already connect to a BPQ node offering
whatspyc's `WHATSPAC` line UI and use it as text. Worth one on-air try, to see real traffic and timing before phase 1.

## The serial chat client (patch 0111)

WhatsPac or APRS Chat from a terminal program on the USB serial port, for a bigger screen and keyboard than the
radio's. `FRAMES` (or `WPS`) at the TNC prompt opens a Frames client, `ACHAT` (or `APRSCHAT`) an APRS Chat one.
`/quit` or Ctrl-C hands the port back. A client sees the same session and chats as
the radio's screens, at the same time.

The two are never one client: WhatsPac runs on the packet channel and APRS Chat on the APRS frequency, so a mixed list
would invite sending on a service the radio isn't tuned to, or the APRS scan on a packet channel (user, 2026-12-11).

| Part | Where | What |
|---|---|---|
| Client | `src/pkt/pkt_cterm.[ch]` | Portable: line editing, commands, both looks, the status bar. `tests/test_cterm.c` |
| Port bridge | `core/aprs/aprs_host.c` | Two rings between the host link task and the UI task; `WPS`/`ACHAT` in `pkt_term` |
| Glue | `core/ui/ui_chatterm.c` | On the UI task beside the session: WhatsPac's chats, or APRS Chat's group |
| Switch | `CONFIG_PKT_CHAT_TERM` | On in `tools/build-image.sh` |

- **Typing.** A line goes to the open chat. Backspace, Ctrl-U (the line), Ctrl-L (redraw), Ctrl-C (quit). Arrow keys
  and other escape sequences are ignored.
- **Commands.** `/chats` (`/c`), `/open N|#channel|CALL` (`/o`), `/next` (`/n`), `/history [N]` (`/h`),
  `/ansi on|off`, `/redraw`, `/quit` (`/q`). WhatsPac's: `/connect`, `/disconnect`, `/status`, `/channels`,
  `/join #NAME`, `/part #NAME`, `/online`. `/open CALL` makes a direct-message chat if there isn't one.
- **Plain** (the default): ASCII only, a character past it shown as `?`. A message from another chat is prefixed
  `[#channel]`, or `(direct)` after a correspondent's name. What you type stays on screen as typed.
- **ANSI** (`/ansi on`, kept in `settings_t.pkt_flags` bit 2): UTF-8, callsigns bold in the radio's station colors (the
  nearest of the 256-color set), times dim, a reverse-video header per chat. A message arriving mid-line is printed
  above it and the line redrawn; a line sent is replaced by the message as stamped, marked "(sending)" until WPS
  has it. Then, if nothing was printed below it since and the terminal said its size, that line is rewritten in place
  with a dim "✓" (cursor saved and restored); otherwise a dim "✓ sent: ..." line follows (plain: "(sent: ...)").
  Tab and Shift-Tab (Right and Left on an empty line) open the next and the previous chat, keeping what was typed.
- **Home** (WhatsPac's client): chat 0, first in the status bar and the Tab order, and where the client opens when
  nothing is unread. Its page: the session if not online, who is online, the channel directory (joined ones marked,
  with what's new). `/open 0` or `/open home`; a line typed there isn't sent.
- **Status bar** (ANSI): the bottom row lists every chat, numbered as `/open N` takes them, the open one in brackets and
  "+n" after any with n new (` [1:#Lounge]  2:2E0SIP +2`); WhatsPac's state is at the right end (a narrow window cuts the chats, not the state). A
  serial terminal never says its size or that it was resized, so the client asks with the cursor position report
  (`ESC 7 ESC[999;999H ESC[6n ESC 8 ESC[6n`: the far corner's position is the size, then where the cursor really is)
  at open, on Ctrl-L or `/redraw`, when a chat is opened, and every 15 s while nothing is typed. The replies are taken
  out of the input. It then sets a scroll region above the bottom row. A terminal that doesn't answer gets no bar and
  just scrolls.
- **Pacing.** History goes out a message at a time as the port's 2 KB ring has room, so a long chat never overflows
  it.

## Open questions

1. **Server.** Which WPS do we test against first: our own on the VM/LinBPQ only, or also a public one (MB7NPW? which
   route from here)?
2. **History across power-off.** RAM only, the persisted baseline alone, or message text in flash? If flash, is there
   a free area in the DM-32's SPI flash outside the codeplug?
3. **Clock.** Answered by docs/CLOCK-PLAN.md: the RTC, GPS (only while it's on for position) and the `ue`-self
   time are all sources of one time service.
4. **App code.** Ask k-ahn2 for one (e.g. `DM3`) so WPS can tell us about versions?
5. **Branch and patch number.** This plan is on `whatspac`. Firmware work goes on the same branch. Its first patch takes
   the number after the highest on main and every branch at the time (0105 now: 0104 is the AX.25 cancel), not 0103:
   prepare.sh applies patches in number order, so a 0103 would land before 0104 and could break its context.
6. **Compression.** Keep the radio's sends plain (the default now), or report the split-delimiter drop to WPS first and
   compress once it's fixed? Plain costs about 300 B once a session.
