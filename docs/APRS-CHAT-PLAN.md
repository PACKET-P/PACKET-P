<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# APRS Chat: plan

Status: done (patch 0059, 2026-12-08), checked on air between two DM-32s.

A chat window for APRS group messages: send to a group such as `CQ` with no acknowledgement, show everything sent to
that group as a conversation (callsign, message below), each callsign in its own color.

## What it is on air

- An ordinary APRS message (APRS101 chapter 14): `:CQ       :text`, the addressee padded to 9 characters, with no
  `{msgno`. No message number means no acknowledgement is expected, and nobody sends one.
- `CQ` is the default group. Yaesu radios offer `ALL`, `QST` and `CQ` as message group codes, so a group name is a
  settable addressee, not a fixed one.
- Sent once on the APRS path set on the APRS page, on the APRS frequency in the APRS modem, like any other APRS
  frame. No retries.

## Behavior

**Sending**
- The Chat screen's compose line takes up to 67 characters (APRS's message limit).
- OK sends it to the group. The line appears in the window at once under our own callsign.
- If APRS can't send (no callsign, no frequency), a toast says why, as Send now does.

**Receiving**
- A message whose addressee is the group (case-insensitive, trailing spaces ignored) goes into the chat window,
  whoever sent it.
- **Our own messages coming back through a digipeater are ignored.** `aprs_rx_frame` already drops any frame
  whose source is our callsign before parsing. The comparison is callsign and SSID (`ax25_addr_equal`), so our
  other SSIDs (another radio of ours) are still shown. A host test pins both.
- **Duplicates are dropped.** With no message number, the same station's message heard direct and again through
  a digipeater would show twice. A copy with the same sender and the same text within 30 s is dropped, using the
  engine's existing dedup hash.
- Messages to our own callsign stay in Messages, as now. Acks and rejects are never chat.
- Bulletins (`BLN*`) are not chat, unless we later decide to add them as a second group.

**Notifications**
- An unread count on the Chat menu row.
- Optionally the home banner ("Chat: CALL") the way a direct message raises it. Proposed: off by default, a
  setting later.

## The window

- **Location:** the main menu's 2, after Messages (user, 2026-12-09; it was the APRS page's first row). Contacts are
  hidden; the APRS message screen offers the 8 stations messaged last instead (saved with the settings). Title "Chat CQ"
  (the group).
- **Layout:** each message is a block, oldest at the top, newest at the bottom, following new messages unless
  the user has scrolled up (as the packet Terminal does: `pt_follow`).
  - Line 1: the callsign in its color, the age right-aligned in dim ("2m").
  - Then the text in the normal color, wrapped to the width (240 px, the tiny font; about 3 lines for a full
    67-character message).
- **Our own lines:** the callsign in the theme's accent color, with "(me)", or the line right-aligned. Proposed:
  accent color, left-aligned like the rest; simpler and readable.
- **Colors:** a palette of 6-8 colors that read on the theme background, chosen by a hash of the callsign
  including SSID, so a station keeps its color for the session.
  - The no-color build (`uiFlowTestNoColor`) shows the callsign in the normal color with a marker instead.
- **Keys:**
  - Up/Down and the knob scroll.
  - OK opens the compose line, using the radio's existing text entry (`text_edit.h`, as Compose and the packet
    Terminal use). OK sends; Back cancels.
  - A long OK on a message offers "Reply direct": a normal acked message to that station through the existing
    Compose.
- **Empty window:** "No chat yet: OK to write".

## Storage and cost

- **RAM:** a ring of chat records in the APRS engine, about 1 KB:
  - each record is the sender (10 B), the time (4 B), a flag (ours), the length, and the text (up to 67 B);
  - variable-length records, so short messages take little;
  - about 12-20 messages kept, the oldest dropped.
  - Lost on power-off, like the station list. RAM is the radio's scarce resource (about 14 KB free at the last
    count), so not more than this without asking.
- **Flash:** a few KB of code behind a new switch `CONFIG_APRS_CHAT` (on in DM32-packet's build), following
  RadioFoundry's rule that size costs go behind a switch.
- **Separate send path.** Today's message sender has one outgoing slot (`aprs_s.out`), and a no-ack message
  replaces whatever is in it. A chat line sent while a direct message waits for its ack would cancel that
  message's retries. Chat therefore queues its frame directly (a new queue kind next to K_MSG) and never touches
  `aprs_s.out`.

## Listening

Chat hears only what the radio receives, and APRS receive runs only on the APRS frequency in FM: the same limit the
digipeater mode is being built to remove. Options:
1. **Chat holds the APRS frequency while its screen is open**, with the digipeater mode's override, released on
   leaving the screen. Messages are only collected while it's open, or while the radio is anyway on the APRS
   frequency or in digipeater mode. Recommended.
2. Chat collects only when the radio is already on the APRS frequency, with a hint on the screen when it isn't.
3. A "Chat mode" that holds the frequency until turned off, like the digipeater.

## Settings

- **Group:** the addressee, default `CQ`, typed like the Mail BBS setting (letters, digits, up to 9). A saved
  setting needs a settings-record change, which DM32-packet always asks about first (UPSTREAM-STRATEGY.md).
  Alternative: a fixed `CQ` for a first version, no settings change.
- **Banner on new chat:** later, if wanted.

## Debug link and tests

**Debug link** (for unattended on-air tests)
- `aprs.chat_count` and `aprs.chat_serial` in the APRS view;
- an op to send a chat line;
- an op to read the ring.

**Host tests** (aprsRadioTest / aprsRadioTestPkt)
- A CQ message is stored with its sender.
- The same message via a digipeater within 30 s is stored once.
- Our own message digipeated back is not stored.
- A message to another addressee, an ack, or a bulletin is not stored.
- The sent frame has no `{` message number and the configured path.
- Sending chat leaves a pending acked direct message and its retries untouched.
- The ring drops the oldest.

**UI flow tests**
- The Chat row opens `screen=chat`.
- Compose and send shows our line.
- A received message shows callsign then text.
- Scrolling, and follow mode.
- The empty-window text.
- A gallery screenshot.

**On air**
- Radio 1 and radio 2 on 438.800, both in Chat. Each sends 5 lines; each window shows the other's 5 and its own
  5 once each.
- With radio 2 digipeating (wide), radio 1's lines come back to radio 1 and are not shown twice.

## Decisions (user, 2026-12-08)

1. Own-message drop: same callsign and SSID only (already how it works).
2. Duplicates: same sender and text within 30 s dropped.
3. Group: settable (settings-record change agreed), default `CQ`.
4. Listening: Chat holds the APRS frequency while its screen is open (the digipeater override).
5. Our own lines: accent color, left-aligned.
6. Home banner for new chat messages: yes.
