<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Live screen capture from two DM-32UVs (plan, 2026-12-09)

Goal: record a live two-way packet demo from two real DM-32UVs as clean rendered video, not a camera on the LCD.
Each radio streams its screen over its programming cable, and a host tool shows and records both side by side. The far
end may also be the PACKET-HS-7021 hat or the RP2350 node, shown as a log panel.

## Status (2026-12-09)

- Patch 0082 (`screen-row-stream`, `CONFIG_SCREEN_STREAM`, on in `tools/build-image.sh`) and `tools/screencap.py`.
  Built on the VM with no warnings: 964 B flash and 160 B RAM over the switch off, which also builds clean. Host test
  `debuglinkTest` passes (3844 checks).
- Checked end to end in DM32EMU on the VM (scripts in `/root/screencap`): two emulated radios at once, every frame
  whole, no errors, no forced frames. Idle polling costs about 450 B/s a radio. Frames replaced within one pass are
  skipped (the latest whole frame is shown).
- **Not yet on a radio.** Next: milestone 1's bench on hardware (bytes, latency, packet loss and CPU with capture on
  vs off), then `--record` / `--preview` on the laptop (the VM has no ffmpeg).

## Decisions (user, 2026-12-09)

- No emulator mirror. Received traffic, CSMA, retries and beacons would make an emulator driven by key presses drift
  from the radio. The emulator would draw the same 240x320 pixels anyway, so it adds no quality.
- Stream only changed rows, not whole frames: the link is slow (115200 baud), and packet RX needs the CPU.
- Present only complete frames. The host updates its displayed copy only when it holds every changed row of one
  frame, never a half-updated screen.
- Two DM-32s at once, one cable each (radio 1 on USB0, radio 2 on USB1).

## What exists (RadioFoundry)

- `DL_CMD_SCREENSHOT` (0x05), packed form (`docs/spec/debuglink.md` 3.3): 4 bpp + palette, LZ4. **It re-encodes the
  whole frame buffer (38.4 KB at 240x320x4 bpp) for every 1000-byte chunk** and holds the UI with `gfx_hold` while it
  is read. Too costly to run continuously.
- `core/ui/gfx.c`: a per-row hash at `gfx_flush` sets `row_new` bits. `gfx_row_next` / `gfx_rows_take` /
  `gfx_rows_mark_all` read them, but only under `CONFIG_NET_WEBCTL` (the web control's screen stream).
- `gfx_frame_idle(&frames)`: frames begun vs done, i.e. whether a frame is being drawn now.
- `platform/hrc7000/uart.c`: 115200 8N1, about 11.5 KB/s. TX is polled at the host task's priority, but it sleeps a
  tick every 64 bytes once the FIFO is full, so a 1 KB reply (89 ms on the wire) is mostly sleeping.

## Firmware: patch `0082-screen-row-stream`

1. **A dirty-row bitmap of its own** (40 bytes for 320 rows), set by `gfx_flush` next to `row_new`. It is separate so
   it cannot fight web control if that is built in.
2. **A content generation counter**, bumped by `gfx_flush` only when at least one row changed. Unlike the frame
   count, it stays still while the UI redraws an unchanged screen, so the host can see when a screen is stable.
3. **SCREENSHOT format 4, "rows"**. Request: `format u8 = 4`, `flags u8` (bit 0: restart, so mark all rows dirty).
   - If a frame is being drawn, the reply is BUSY and no rows are taken; the host retries 20 ms later.
   - Otherwise, a reply with: header (size, bpp, insets, generation, a palette-changed flag plus the palette only when
     it changed, and `more`), then records of `row u16, count u8, encoded bytes` for runs of dirty rows. Each reply
     is filled to at most 1000 bytes, and the rows it carries are taken (their bits cleared).
   - Each reply is encoded on its own (stateless LZ4 block, or nibble RLE if that is cheaper on the CK803), and each
     changed row is encoded once. The whole frame is never re-encoded, and the UI is not held.
   - `more = 0` when no dirty rows are left. An idle poll is then a short header, about 20 bytes.
4. Built for the DM-32 packet image only (a `CONFIG_SCREEN_STREAM` switch), with a host test in `tests/host` for the
   encoder and the bitmap.

## Host: `tools/screencap.py`

- One reader thread per radio, each with its own debug link (`rfoundry_debug.DebugLink`), a back buffer and a front
  buffer.
- **The complete-frame rule.** A pass reads replies until `more = 0`.
  - If the generation in the first and the last reply is the same, the back buffer holds exactly one frame: copy it to
    the front buffer and timestamp it.
  - If the generation changed during the pass, the new frame's changed rows are already marked dirty again. Keep
    reading and do not present until a pass is clean.
  - Rows are only served between frames (BUSY otherwise), so no half-drawn row is ever read.
- Polls every 50 to 100 ms when idle, and starts a new pass at once after one that had rows.
- **Output:**
  - A preview window per radio (WSLg), which OBS can also capture.
  - `--record out.mp4`: both radios side by side at a whole-number scale (default 4x, 960x1280 each, nearest
    neighbour), optionally on a radio photo, piped as raw RGB at a fixed 30 fps to ffmpeg (each frame repeats until
    the next complete one).
  - `--png-dir`: every presented frame as a PNG with its time, for stills and checking.
- **Far-end panel** (hat or RP2350 node): those have no screen. Show their KISS / log port as a timestamped text panel
  in the composite, or leave it to an OBS terminal source.

## Estimates (to be measured)

| Update | Raw rows | Sent (guess) | At 115200 |
|---|---|---|---|
| New chat line, 12-16 rows | 1.5-2 KB | 0.3-0.6 KB | 30-60 ms |
| Whole screen (menu change) | 38.4 KB | 3-5 KB | 0.3-0.5 s |
| Idle poll, every 100 ms | - | about 20 B | about 2 % of the link |

## Risks and checks

- **CPU during RX.** Encoding touches only changed rows, and UART TX sleeps between 64-byte bursts, so the cost should
  be small, but the host task runs above the UI. If it competes with the modem, raise `--poll-ms` or cap bytes per
  second in the stream.
  - Bench: frame loss and CPU (method in [FSK-RX-CPU.md](FSK-RX-CPU.md)) with capture off vs on, at 1200 AFSK, 9600
    and 19200CI, with the screen updating (Chat receiving).
- **The cable is shared.** The programming cable is also the host link (KISS / PPP). During a capture the radio cannot
  be a KISS TNC on the same cable unless the two are multiplexed. Fine for the built-in Chat / APRS screens.
- **A screen that never settles** (a moving meter, seconds on a clock) gives few clean passes. Count skipped passes in
  the tool. If it bites, present after N passes anyway and log it, or slow that element down while capturing.
- **Palette changes**: 4 bpp indices only mean something with the palette. A palette change marks every row dirty.

## Milestones

1. Firmware patch + `screencap.py --png-dir` on one radio: check the complete-frame rule, measure bytes, latency and
   CPU, and run the RX bench above.
2. Two radios, live preview + `--record`.
3. Polish: radio photo frame, far-end log panel, OBS notes.

Builds and radio tests follow the usual rule: on the build VM and the bench, only when the user asks.
