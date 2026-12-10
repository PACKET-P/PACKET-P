#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Live screen capture from one or more DM-32UVs over the debug link, for demo videos (docs/SCREEN-CAPTURE-PLAN.md).

Each radio sends only the frame buffer rows that changed (SCREENSHOT format 4, CONFIG_SCREEN_STREAM; RadioFoundry
docs/spec/debuglink.md 3.3). A copy is shown only when it holds one whole frame: a pass of replies that began and ended
at the same generation. The radios go side by side, scaled by a whole number (nearest neighbor), to a preview window
(Tk, redrawn only when a frame arrives), a video file (ffmpeg) and/or a PNG per new frame.

  tools/screencap.py --port /dev/ttyUSB0 --port /dev/ttyUSB1 --preview --record demo.mp4
  tools/screencap.py --port /dev/ttyUSB0 --png-dir shots --duration 30 --stats

Needs numpy and pyserial; Pillow (with ImageTk) for --preview, --png-dir and --label; ffmpeg for --record. A port is anything rfoundry_debug.DebugLink opens (a serial device,
or socket://host:port for an emulator's UART).
"""
import argparse
import os
import queue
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
        self.rtt = []               # request round trips (s) since the last stats line
        self.pass_s = []            # from the first reply with rows to the frame shown (s), the same
        self.geom = None
        self.back = None
        self.palette = None
        self.t_shown = 0.0          # time.monotonic() of the last frame shown
        self.todo = queue.Queue()   # (fn, done, result) calls on the link, made between requests (call())

    def call(self, fn, timeout=30.0):
        """fn(link) on the reader's own debug link, between its requests (a port opens once); returns its result"""
        done, result = threading.Event(), []
        self.todo.put((fn, done, result))
        if not done.wait(timeout):
            raise TimeoutError("the reader made no call in %.0f s" % timeout)
        ok, value = result[0]
        if not ok:
            raise value
        return value

    def run(self):
        link = None
        restart = True
        gen0, rows, dirty, first, t_rows = None, 0, 0, True, None
        while self.running:
            try:
                if link is None:
                    link = R.DebugLink(self.port, timeout=0.5)
                while not self.todo.empty():
                    fn, done, result = self.todo.get()
                    try:
                        result.append((True, fn(link)))
                    except Exception as e:
                        result.append((False, e))
                    done.set()
                t = time.monotonic()
                _, r = link.request(R.SCREENSHOT, struct.pack("<IB", REQ_RESTART if restart else 0, SHOT_ROWS),
                                    busy_wait=0)
                self.rtt.append(time.monotonic() - t)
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
                if nrec and t_rows is None:
                    t_rows = t
            except (ValueError, IndexError, struct.error) as e:
                print(f"{self.label}: bad record ({e}): reading every row again", file=sys.stderr)
                self.stats["errors"] += 1
                restart, gen0, rows = True, None, 0
                continue
            if fl & F_DRAWING:
                self.stats["drawing"] += 1
                time.sleep(0.005)
                continue
            if gen0 is None:
                gen0 = gen
            if fl & F_MORE:
                continue
            # The end of a pass
            if gen == gen0:
                if t_rows is not None or first:     # rows came since the last frame shown (this pass or before)
                    self.show()
                    first = False
                    if t_rows is not None:
                        self.pass_s.append(time.monotonic() - t_rows)
                    t_rows = None
                dirty = 0
            else:
                self.stats["dirty"] += 1
                dirty += 1
                if dirty >= DIRTY_MAX:      # a screen that never settles: show it anyway
                    self.stats["forced"] += 1
                    self.show()
                    dirty, t_rows = 0, None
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
            self.t_shown = time.monotonic()
            self.shown += 1
            n = self.shown
        if self.png_dir:
            from PIL import Image
            big = img.repeat(self.scale, axis=0).repeat(self.scale, axis=1)
            Image.fromarray(big).save(os.path.join(self.png_dir, f"{self.label}-{n:05d}-{time.time():.3f}.png"))

    def latest(self):
        with self.lock:
            return self.image


GAP = 8                     # pixels between and around the radios, at the panel's own size
LABEL_H = 14                # the label strip under each radio, the same


class Composite:
    """The radios side by side at the panel's own size (scaled later, in C: Pillow for the preview, ffmpeg for the
    recording), with a label under each. Rebuilt only when a radio has shown a new frame."""

    def __init__(self, radios, labels):
        self.radios, self.labels = radios, labels
        self.seen = None
        self.img = None
        self.lock = threading.Lock()
        self.font = None
        if labels:
            from PIL import ImageFont
            try:
                self.font = ImageFont.load_default(size=11)
            except TypeError:           # Pillow before 10.1: the bitmap font
                self.font = ImageFont.load_default()

    def get(self):
        """(image, changed): the composite as (H, W, 3) uint8, and whether it changed since the last call"""
        with self.lock:
            seen = tuple(rd.shown for rd in self.radios)
            if seen == self.seen and self.img is not None:
                return self.img, False
            self.seen = seen
            imgs = [rd.latest() for rd in self.radios]
            imgs = [i if i is not None else np.zeros((320, 240, 3), dtype=np.uint8) for i in imgs]
            lab_h = LABEL_H if self.labels else 0
            H = max(i.shape[0] for i in imgs) + 2 * GAP + lab_h
            W = sum(i.shape[1] for i in imgs) + GAP * (len(imgs) + 1)
            H, W = H + (H & 1), W + (W & 1)            # even, for yuv420p
            canvas = np.zeros((H, W, 3), dtype=np.uint8)
            x = GAP
            for i in imgs:
                canvas[GAP:GAP + i.shape[0], x:x + i.shape[1]] = i
                x += i.shape[1] + GAP
            if self.labels:
                from PIL import Image, ImageDraw
                pic = Image.fromarray(canvas)
                d = ImageDraw.Draw(pic)
                x = GAP
                for rd, i in zip(self.radios, imgs):
                    d.text((x, GAP + i.shape[0] + 2), rd.label, fill=(200, 200, 200), font=self.font)
                    x += i.shape[1] + GAP
                canvas = np.asarray(pic)
            self.img = canvas
            return canvas, True


def record(comp, path, scale, fps, stop):
    """Feed ffmpeg the composite at a constant frame rate, at the panel's own size: it scales (nearest neighbor)"""
    img, _ = comp.get()
    H, W = img.shape[:2]
    p = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pixel_format", "rgb24",
                          "-video_size", f"{W}x{H}", "-framerate", str(fps), "-i", "-",
                          "-vf", f"scale=iw*{scale}:ih*{scale}:flags=neighbor", "-c:v", "libx264", "-preset",
                          "veryfast", "-crf", "18", "-pix_fmt", "yuv420p", path], stdin=subprocess.PIPE)
    tick, nxt = 1.0 / fps, time.monotonic()
    data = img.tobytes()
    try:
        while not stop.is_set():
            img, changed = comp.get()
            if changed:
                if img.shape[:2] != (H, W):
                    print("record: the composite changed size; stopping the recording", file=sys.stderr)
                    break
                data = img.tobytes()
            p.stdin.write(data)
            nxt += tick
            time.sleep(max(0.0, nxt - time.monotonic()))
    except (BrokenPipeError, OSError) as e:
        print(f"record: {e}", file=sys.stderr)
    try:
        p.stdin.close()
    except OSError:
        pass
    p.wait()


def stats_line(rd, t0):
    s = rd.stats
    rtt, rd.rtt = rd.rtt, []
    ps, rd.pass_s = rd.pass_s, []
    ms = lambda v: f"{1000 * sum(v) / len(v):.0f}" if v else "-"
    mx = lambda v: f"{1000 * max(v):.0f}" if v else "-"
    return (f"{rd.label}: shown {rd.shown}, {s['bytes'] / (time.monotonic() - t0):.0f} B/s, replies {s['replies']}, "
            f"round trip {ms(rtt)} ms (max {mx(rtt)}), changes {ms(ps)} ms to show (max {mx(ps)}), drawing "
            f"{s['drawing']}, unsettled {s['dirty']}, forced {s['forced']}, errors {s['errors']}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port", action="append", required=True, help="a radio's debug link (repeat for more radios)")
    ap.add_argument("--label", action="append", default=[], help="a name for each radio, in --port order")
    ap.add_argument("--scale", type=int, default=3, help="whole-number scale (default 3: 720x960 a radio)")
    ap.add_argument("--fps", type=float, default=30.0, help="the recording's frame rate (default 30)")
    ap.add_argument("--poll-ms", type=int, default=25, help="idle poll interval (default 25 ms)")
    ap.add_argument("--preview", action="store_true", help="show the radios in a window (Tk)")
    ap.add_argument("--record", metavar="FILE", help="write the composite to a video file with ffmpeg")
    ap.add_argument("--png-dir", metavar="DIR", help="save each radio's new frames as PNGs (scaled)")
    ap.add_argument("--duration", type=float, help="stop after this many seconds")
    ap.add_argument("--stats", action="store_true", help="print link and timing counts every 5 s")
    a = ap.parse_args()
    if a.png_dir:
        os.makedirs(a.png_dir, exist_ok=True)
    labels = a.label + [f"radio{i + 1}" for i in range(len(a.label), len(a.port))]
    radios = [Radio(p, l, a.poll_ms / 1000.0, a.png_dir, a.scale) for p, l in zip(a.port, labels)]
    for rd in radios:
        rd.start()
    comp = Composite(radios, bool(a.label))
    stop = threading.Event()
    rec = None
    if a.record:
        rec = threading.Thread(target=record, args=(comp, a.record, a.scale, a.fps, stop), daemon=True)
        rec.start()
    t0 = time.monotonic()
    state = {"next_stats": t0 + 5}

    def housekeeping():
        """True while the capture should go on"""
        now = time.monotonic()
        if a.stats and now >= state["next_stats"]:
            state["next_stats"] += 5
            for rd in radios:
                print(stats_line(rd, t0), file=sys.stderr)
        return not stop.is_set() and not (a.duration and now - t0 >= a.duration)

    try:
        if a.preview:
            import tkinter as tk
            from PIL import Image, ImageTk
            root = tk.Tk()
            root.title("screencap")
            root.configure(background="black")
            view = tk.Label(root, borderwidth=0, background="black")
            view.pack()
            root.protocol("WM_DELETE_WINDOW", stop.set)

            def update():
                img, changed = comp.get()
                if changed:     # only a new whole frame is drawn: nothing queues, so nothing lags
                    h, w = img.shape[:2]
                    big = Image.fromarray(img).resize((w * a.scale, h * a.scale), getattr(Image, "Resampling", Image).NEAREST)
                    view.photo = ImageTk.PhotoImage(big)
                    view.configure(image=view.photo)
                if housekeeping():
                    root.after(5, update)
                else:
                    root.quit()
            root.after(0, update)
            root.mainloop()
            root.destroy()
        else:
            while housekeeping():
                time.sleep(0.05)
    except KeyboardInterrupt:
        pass
    stop.set()
    for rd in radios:
        rd.running = False
    if rec is not None:
        rec.join()
    for rd in radios:
        rd.join(timeout=2)
        s = rd.stats
        print(f"{rd.label}: {rd.shown} frames shown, {s['bytes']} bytes in {s['replies']} replies, "
              f"{s['forced']} forced, {s['errors']} errors", file=sys.stderr)


if __name__ == "__main__":
    main()
