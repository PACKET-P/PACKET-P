#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Live screen capture from one or more DM-32UVs over the debug link, for demo videos (docs/SCREEN-CAPTURE-PLAN.md).

Each radio sends only the frame buffer rows that changed (SCREENSHOT format 4, CONFIG_SCREEN_STREAM; RadioFoundry
docs/spec/debuglink.md 3.3). A copy is shown only when it holds one whole frame: a pass of replies that began and ended
at the same generation. The radios go side by side, scaled by a whole number (nearest neighbor), to a preview window
(ffplay), a video file (ffmpeg) and/or a PNG per new frame.

  tools/screencap.py --port /dev/ttyUSB0 --port /dev/ttyUSB1 --preview --record demo.mp4
  tools/screencap.py --port /dev/ttyUSB0 --png-dir shots --duration 30 --stats

Needs numpy, and Pillow for --png-dir and --label. A port is anything rfoundry_debug.DebugLink opens (a serial device,
or socket://host:port for an emulator's UART).
"""
import argparse
import os
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "build/rf/tools"))
import rfoundry_debug as R  # noqa: E402

SHOT_ROWS = 4
HDR = 20                    # reply bytes before the palette, after the status
F_DRAWING, F_SAFE, F_MORE, F_PALETTE = 0x01, 0x02, 0x04, 0x08
REQ_RESTART = 0x01
DIRTY_MAX = 8               # passes in a row that never settle before a frame is shown anyway (counted)


def rgb565_lut(pal):
    """(16, 3) uint8 RGB from 16 RGB565 colors"""
    p = np.array(pal, dtype=np.uint32)
    r, g, b = (p >> 11) & 31, (p >> 5) & 63, p & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=1).astype(np.uint8)


class Radio(threading.Thread):
    """One radio's reader: a copy of its frame buffer, and the last whole frame as an RGB image of the panel"""

    def __init__(self, port, label, poll_s, png_dir=None, scale=1):
        super().__init__(daemon=True)
        self.port, self.label, self.poll_s = port, label, poll_s
        self.png_dir, self.scale = png_dir, scale
        self.lock = threading.Lock()
        self.image = None           # the last whole frame (h, w, 3), the whole panel
        self.shown = 0              # frames shown
        self.running = True
        self.stats = dict(bytes=0, replies=0, drawing=0, dirty=0, forced=0, errors=0)
        self.geom = None
        self.back = None
        self.palette = None

    def run(self):
        link = None
        restart = True
        gen0, rows, dirty, first = None, 0, 0, True
        while self.running:
            try:
                if link is None:
                    link = R.DebugLink(self.port, timeout=0.5)
                _, r = link.request(R.SCREENSHOT, struct.pack("<IB", REQ_RESTART if restart else 0, SHOT_ROWS),
                                    busy_wait=0)
            except (R.DebugLinkError, OSError) as e:
                self.stats["errors"] += 1
                if self.stats["errors"] <= 3 or self.stats["errors"] % 50 == 0:
                    print(f"{self.label}: {e}", file=sys.stderr)
                if link is not None and isinstance(e, OSError):
                    try:
                        link.close()
                    except Exception:
                        pass
                    link = None
                restart, gen0, rows = True, None, 0
                time.sleep(0.5)
                continue
            self.stats["bytes"] += len(r) + 9        # framing: header, status, CRC
            self.stats["replies"] += 1
            w, h, bpp, fmt, it, ib, il, ir, gen, frame, fl, nrec = struct.unpack_from("<HHBB4BIIBB", r)
            if fmt != SHOT_ROWS:
                raise SystemExit(f"{self.label}: the firmware answered format {fmt}: built without CONFIG_SCREEN_STREAM?")
            restart = False
            pos = HDR
            if fl & F_PALETTE:
                self.palette = rgb565_lut(struct.unpack_from("<16H", r, pos))
                pos += 32
            geom = (w, h, bpp, (it, ib, il, ir), bool(fl & F_SAFE))
            if geom != self.geom:
                had = self.geom is not None
                self.set_geometry(geom)
                if had:                     # the panel changed under us: everything again
                    restart, gen0, rows = True, None, 0
                    continue
            try:
                for _ in range(nrec):
                    y, k, ln = struct.unpack_from("<HBH", r, pos)
                    blk = R.lz4_block(bytes(r[pos + 5:pos + 5 + ln]), k * self.stride)
                    self.back[y * self.stride:(y + k) * self.stride] = blk
                    pos += 5 + ln
                    rows += k
            except (ValueError, IndexError, struct.error) as e:
                print(f"{self.label}: bad record ({e}): reading every row again", file=sys.stderr)
                self.stats["errors"] += 1
                restart, gen0, rows = True, None, 0
                continue
            if fl & F_DRAWING:
                self.stats["drawing"] += 1
                time.sleep(0.02)
                continue
            if gen0 is None:
                gen0 = gen
            if fl & F_MORE:
                continue
            # The end of a pass
            if gen == gen0:
                if rows or first:
                    self.show()
                    first = False
                dirty = 0
            else:
                self.stats["dirty"] += 1
                dirty += 1
                if dirty >= DIRTY_MAX:      # a screen that never settles: show it anyway
                    self.stats["forced"] += 1
                    self.show()
                    dirty = 0
            changed = rows > 0
            gen0, rows = None, 0
            if not changed:
                time.sleep(self.poll_s)
        if link is not None:
            link.close()

    def set_geometry(self, geom):
        w, h, bpp, (it, ib, il, ir), safe = geom
        fw, fh = (w - il - ir, h - it - ib) if safe else (w, h)
        self.stride = {1: (fw + 7) // 8, 4: (fw + 1) // 2, 16: fw * 2}[bpp]
        self.geom, self.fw, self.fh = geom, fw, fh
        self.back = bytearray(self.stride * fh)

    def render(self):
        """The copy as an RGB image of the whole panel"""
        w, h, bpp, (it, ib, il, ir), safe = self.geom
        a = np.frombuffer(bytes(self.back), dtype=np.uint8).reshape(self.fh, self.stride)
        if bpp == 4:
            lut = self.palette if self.palette is not None else rgb565_lut([0x0000, 0xFFFF] * 8)
            idx = np.empty((self.fh, self.stride * 2), dtype=np.uint8)
            idx[:, 0::2], idx[:, 1::2] = a >> 4, a & 15
            inner = lut[idx[:, :self.fw]]
            bg = lut[0]
        elif bpp == 1:
            bits = np.unpackbits(a, axis=1)[:, :self.fw]
            paper, ink = np.array([0xC8, 0xD0, 0xB8], np.uint8), np.array([0x14, 0x18, 0x10], np.uint8)
            inner = np.where(bits[..., None] == 1, ink, paper)
            bg = paper
        else:
            p = a.view("<u2")[:, :self.fw].astype(np.uint32)
            r, g, b = (p >> 11) & 31, (p >> 5) & 63, p & 31
            inner = np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=2).astype(np.uint8)
            bg = np.zeros(3, np.uint8)
        if not safe:
            return inner
        img = np.empty((h, w, 3), dtype=np.uint8)
        img[:] = bg
        img[it:it + self.fh, il:il + self.fw] = inner
        return img

    def show(self):
        img = self.render()
        with self.lock:
            self.image = img
            self.shown += 1
            n = self.shown
        if self.png_dir:
            from PIL import Image
            big = img.repeat(self.scale, axis=0).repeat(self.scale, axis=1)
            Image.fromarray(big).save(os.path.join(self.png_dir, f"{self.label}-{n:05d}-{time.time():.3f}.png"))

    def latest(self):
        with self.lock:
            return self.image


def compose(radios, scale, labels, font):
    """The radios side by side, each scaled, with a gap and an optional label under each"""
    gap = 8 * scale
    imgs = []
    for rd in radios:
        img = rd.latest()
        if img is None:
            img = np.zeros((320, 240, 3), dtype=np.uint8)
        imgs.append(img.repeat(scale, axis=0).repeat(scale, axis=1))
    lab_h = (12 * scale) if labels else 0
    H = max(i.shape[0] for i in imgs) + 2 * gap + lab_h
    W = sum(i.shape[1] for i in imgs) + gap * (len(imgs) + 1)
    H, W = H + (H & 1), W + (W & 1)            # even, for yuv420p
    canvas = np.zeros((H, W, 3), dtype=np.uint8)
    x = gap
    for i in imgs:
        canvas[gap:gap + i.shape[0], x:x + i.shape[1]] = i
        x += i.shape[1] + gap
    if labels:
        from PIL import Image, ImageDraw
        pic = Image.fromarray(canvas)
        d = ImageDraw.Draw(pic)
        x = gap
        for rd, i in zip(radios, imgs):
            d.text((x, gap + i.shape[0] + 2 * scale), rd.label, fill=(200, 200, 200), font=font)
            x += i.shape[1] + gap
        canvas = np.asarray(pic)
    return canvas


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port", action="append", required=True, help="a radio's debug link (repeat for more radios)")
    ap.add_argument("--label", action="append", default=[], help="a name for each radio, in --port order")
    ap.add_argument("--scale", type=int, default=3, help="whole-number scale (default 3: 720x960 a radio)")
    ap.add_argument("--fps", type=float, default=30.0, help="output frame rate (default 30)")
    ap.add_argument("--poll-ms", type=int, default=80, help="idle poll interval (default 80 ms)")
    ap.add_argument("--preview", action="store_true", help="show the composite in an ffplay window")
    ap.add_argument("--record", metavar="FILE", help="write the composite to a video file with ffmpeg")
    ap.add_argument("--png-dir", metavar="DIR", help="save each radio's new frames as PNGs (scaled)")
    ap.add_argument("--duration", type=float, help="stop after this many seconds")
    ap.add_argument("--stats", action="store_true", help="print link and frame counts every 5 s")
    a = ap.parse_args()
    if a.png_dir:
        os.makedirs(a.png_dir, exist_ok=True)
    labels = a.label + [f"radio{i + 1}" for i in range(len(a.label), len(a.port))]
    radios = [Radio(p, l, a.poll_ms / 1000.0, a.png_dir, a.scale) for p, l in zip(a.port, labels)]
    for rd in radios:
        rd.start()

    font = None
    if a.label:
        from PIL import ImageFont
        try:
            font = ImageFont.load_default(size=10 * a.scale)
        except TypeError:
            font = ImageFont.load_default()
    sinks = []
    if a.preview or a.record:
        H, W = compose(radios, a.scale, bool(a.label), font).shape[:2]
        raw = ["-f", "rawvideo", "-pixel_format", "rgb24", "-video_size", f"{W}x{H}", "-framerate", str(a.fps)]
        if a.record:
            sinks.append(subprocess.Popen(["ffmpeg", "-loglevel", "error", "-y"] + raw + ["-i", "-", "-c:v", "libx264",
                                          "-preset", "veryfast", "-crf", "18", "-pix_fmt", "yuv420p", a.record],
                                          stdin=subprocess.PIPE))
        if a.preview:
            sinks.append(subprocess.Popen(["ffplay", "-loglevel", "error", "-fflags", "nobuffer", "-flags", "low_delay",
                                           "-framedrop", "-window_title", "screencap"] + raw + ["-"],
                                          stdin=subprocess.PIPE))
    t0 = time.monotonic()
    tick, next_stats = 1.0 / a.fps, t0 + 5
    nxt = t0
    try:
        while True:
            now = time.monotonic()
            if a.duration and now - t0 >= a.duration:
                break
            if sinks:
                frame = compose(radios, a.scale, bool(a.label), font).tobytes()
                for s in list(sinks):
                    try:
                        s.stdin.write(frame)
                    except (BrokenPipeError, OSError):
                        sinks.remove(s)     # the preview window was closed: the recording goes on
                nxt += tick
                time.sleep(max(0.0, nxt - time.monotonic()))
            else:
                time.sleep(0.1)
            if a.stats and time.monotonic() >= next_stats:
                next_stats += 5
                for rd in radios:
                    s = rd.stats
                    print(f"{rd.label}: shown {rd.shown}, {s['bytes'] / (time.monotonic() - t0):.0f} B/s, replies "
                          f"{s['replies']}, drawing {s['drawing']}, unsettled {s['dirty']}, forced {s['forced']}, "
                          f"errors {s['errors']}", file=sys.stderr)
    except KeyboardInterrupt:
        pass
    for rd in radios:
        rd.running = False
    for s in sinks:
        try:
            s.stdin.close()
        except OSError:
            pass
        s.wait()
    for rd in radios:
        rd.join(timeout=2)
        s = rd.stats
        print(f"{rd.label}: {rd.shown} frames shown, {s['bytes']} bytes in {s['replies']} replies, "
              f"{s['forced']} forced, {s['errors']} errors", file=sys.stderr)


if __name__ == "__main__":
    main()
