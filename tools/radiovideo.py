#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Scripted demo videos of one or more DM-32UVs: each screen shot laid into the radio drawing, with the pressed key
lit up and a key click on the sound track. Two radios can share the picture, side by side, for part of the video.

Two steps, so a video can be re-rendered (other captions, timing, size, voice) without the radios:

  tools/radiovideo.py capture demo.txt --port /dev/ttyUSB0 --out take1      # drive the radio, one shot a step
  tools/radiovideo.py render take1 --out demo.mp4                           # compose the video
  tools/radiovideo.py run demo.txt --port /dev/ttyUSB0 --out take1 --video demo.mp4   # both
  tools/radiovideo.py capture demo.txt --port A=/dev/ttyUSB0 --port B=/dev/ttyUSB1 --out take2   # two radios

capture presses keys over the debug link (KEY, as the web control does) and saves the settled screen after each press
as a PNG, plus take1/timeline.json. After each step it also saves any other radio's screen that changed (one that
received what the first sent, say). render lays each shot into the screen of the radio drawing the RadioFoundry site
uses (build/rf/site/static/img/radios/src/dm32.svg, the one on radiofoundry.org), lights the key it pressed (the
drawing's key-<name> shapes) and mixes a click at each press. The video's timing is the script's, not the radios':
each press gets a short animation and then the new screen for its dwell. watch is the exception: it records every
radio's screen in real time (received packets, say) and plays it back at the same pace.

The script, one step a line (# starts a comment):
  press KEY [DWELL]     press a key, then show the new screen DWELL seconds (default --dwell)
  long KEY [DWELL]      a long press
  type KEYS [DWELL]     press each of KEYS (digits, * and #) in turn, DWELL each (default 0.45)
  caption TEXT          the line under the radios from here on (caption alone clears it)
  pause SECONDS         hold the current screens in the video (the radios are left alone)
  sleep SECONDS         wait on the radios, not in the video (a boot, a menu that loads), then take new shots
  watch SECONDS [EVERY] record the screens as they change for SECONDS, a look every EVERY s (default 0.5)
  shot                  take new shots now
  text "TEXT" [DWELL]   type TEXT in the radio's text editor (Chat's line, a name) by multi-tap: the presses, #
                        for the case, and the wait a second letter on the same key needs; DWELL a press (0.2)
  say "TEXT" [nowait]   a voice-over line (Kokoro, tools/kokoro_tts.py). {KEY} or {long KEY} in TEXT presses that
                        key as the word after it is spoken ("Press {ok} OK to open the menu"); the markers aren't
                        spoken. The next step waits for the line to end, unless nowait.
Two or more radios (A, B, ...: --port A=... --port B=...):
  radio X               the radio the steps after it press keys on (A at first)
  X: STEP               this step on radio X ("B: press ok"); in a say line, {B:ok} or {long B:back}
  layout X [Y] [SECONDS] the radios in the picture from here on, side by side ("layout both" for all of them, "layout
                        B" for B alone, centered); the change slides over SECONDS (default 0.6). All of them at first
  name X TEXT           a label under radio X ("name A G4ABC")
  color X COLOR         radio X's side panels: #rrggbb or red, orange, yellow, green, teal, blue, purple, grey
                        (B is blue unless set, A the drawing's green)
KEY: up down left right ok (or menu, select, green) back (or exit, red) 0-9 star hash, or another debug link key
action (rfoundry_debug.ACTIONS: ptt, monitor, ...) that the drawing doesn't show; those only get the label.

Voice-over: render speaks each say line with Kokoro (default voice bf_emma, British English, at 0.93 speed; --voice, --speed) and
keeps the clips in TAKE/voice/, named by a hash of the voice, speed and text, so a re-render only speaks lines that
changed (a WAV of your own under the same name replaces one). render --script SCRIPT takes the say lines, names and
colors from an edited script, so they can change without the radios, as long as each line presses the same keys. Kokoro needs
Python 3.9+; with --tts-ssh it runs on another machine:
  tools/radiovideo.py render take1 --out demo.mp4 --tts-ssh "ssh vm" --tts-python /root/tts/bin/python

The picture is sized to fit what it shows (two radios side by side are twice as wide); --size WxH (1920x1080, say)
scales it down to fit that frame when it is bigger. Clicks are panned toward the radio pressed.

Needs Pillow, numpy and pyserial; ffmpeg (with librsvg, for the drawing) for render.
"""
import argparse
import hashlib
import io
import json
import math
import os
import re
import shlex
import string
import subprocess
import sys
import tarfile
import tempfile
import time
import wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
RF_TOOLS = ROOT / "build/rf/tools"
DRAWING = ROOT / "build/rf/site/static/img/radios/src/dm32.svg"
sys.path.insert(0, str(RF_TOOLS))

# script key names -> the drawing's key-<name> and the label shown with the press
DRAWN = {"ok": "green", "menu": "green", "select": "green", "back": "red", "exit": "red", "quick": "star",
         "context": "hash"}
LABEL = {"green": "OK", "red": "Back", "up": "Up", "down": "Down", "left": "Left (P1)", "right": "Right (P2)",
         "star": "*", "hash": "#", "ptt": "PTT", "monitor": "Monitor"}
TYPE_KEYS = {"*": "star", "#": "hash"}
# The text editor's multi-tap (RadioFoundry ui_menus.c text_key_fn): each key's characters, the modes # cycles, and
# the window in which the same key steps its character instead of starting the next
TEXT_KEYS = [" 0+#*", ".-/,'&()@_!?1", "ABC2", "DEF3", "GHI4", "JKL5", "MNO6", "PQRS7", "TUV8", "WXYZ9"]
TEXT_UPPER, TEXT_DIGITS, TEXT_LOWER = range(3)
TEXT_WAIT_S = 1.15              # radio seconds between two letters on one key (TEXT_MULTI_MS 1000)
PRESS_S, LONG_S = 0.12, 0.8     # key down to key up in the video: a press, a long press
FADE_S = 0.3                    # the key's light after key up
RIPPLE_S = 0.45
LABEL_S = 1.2                   # how long a press's label stays after key up
FPS = 30
RATE = 48000
RS = getattr(Image, "Resampling", Image)    # Pillow 9.1+ names
MARK = re.compile(r"\{\s*(long\s+)?(?:([A-Z]):)?([^}\s]+)\s*\}")
PREFIX = re.compile(r"^\s*([A-Z]):\s*")
PRESS_GAP = 0.15                # at least this between one marked press's key up and the next press
SAY_GAP = 0.35                  # after a say line, before the next step
DUCK = 0.6                      # clicks while the voice speaks
SLIDE_S = 0.6                   # a layout change
COLORS = {"red": "#8a3a3a", "orange": "#a0622a", "yellow": "#9a8a2e", "green": "#46644d", "teal": "#2f6f6f",
          "blue": "#3f5f8a", "purple": "#64457f", "grey": "#5c6166", "gray": "#5c6166"}
SIDES = {"B": COLORS["blue"]}   # side colors unless the script sets them: B apart from A at a glance
SIDE_GRADIENT = re.compile(r'(<linearGradient id="green"[^>]*>)(.*?)(</linearGradient>)', re.S)


# ---------------------------------------------------------------------------------------------------------- script

def parse_script(path):
    steps = []
    cur = "A"
    for n, line in enumerate(Path(path).read_text(encoding="utf-8").splitlines(), 1):
        m = PREFIX.match(line)
        radio = m.group(1) if m else None
        lex = shlex.shlex(line[m.end():] if m else line, posix=True)
        lex.whitespace_split, lex.commenters = True, "#"
        try:
            words = list(lex)
        except ValueError as e:
            raise SystemExit("%s:%d: %s" % (path, n, e))
        if not words:
            continue
        cmd, args = words[0].lower(), words[1:]
        r = radio or cur

        def num(i, default=None):
            if i < len(args):
                try:
                    return float(args[i])
                except ValueError:
                    raise SystemExit("%s:%d: %r is not a number" % (path, n, args[i]))
            if default is None:
                raise SystemExit("%s:%d: %s needs a number" % (path, n, cmd))
            return default
        if cmd in ("press", "long"):
            if not args:
                raise SystemExit("%s:%d: %s needs a key" % (path, n, cmd))
            steps.append({"do": cmd, "radio": r, "key": key_name(args[0], path, n), "dwell": num(1, -1)})
        elif cmd == "type":
            if not args:
                raise SystemExit("%s:%d: type needs keys" % (path, n))
            keys = [key_name(TYPE_KEYS.get(c, c), path, n) for c in args[0]]
            steps.append({"do": "type", "radio": r, "keys": keys, "dwell": num(1, 0.45)})
        elif cmd == "text":
            if not args:
                raise SystemExit("%s:%d: text needs words" % (path, n))
            dw = 0.2
            if len(args) > 1 and re.fullmatch(r"[\d.]+", args[-1]):
                dw = num(len(args) - 1)
                args = args[:-1]
            text = " ".join(args)
            try:
                text_presses(text)
            except ValueError as e:
                raise SystemExit("%s:%d: %s" % (path, n, e))
            steps.append({"do": "text", "radio": r, "text": text, "dwell": dw})
        elif cmd == "caption":
            steps.append({"do": "caption", "text": " ".join(args)})
        elif cmd in ("pause", "sleep"):
            steps.append({"do": cmd, "s": num(0)})
        elif cmd == "watch":
            steps.append({"do": "watch", "s": num(0), "every": num(1, 0.5)})
        elif cmd == "shot":
            steps.append({"do": "shot"})
        elif cmd == "say":
            nowait = bool(args) and args[-1].lower() == "nowait"
            text, marks = parse_say(" ".join(args[:-1] if nowait else args), r, path, n)
            if not text:
                raise SystemExit("%s:%d: say needs words" % (path, n))
            steps.append({"do": "say", "text": text, "marks": marks, "nowait": nowait})
        elif cmd == "radio":
            if len(args) != 1 or not re.fullmatch(r"[A-Z]", args[0]):
                raise SystemExit("%s:%d: radio needs a letter (A, B, ...)" % (path, n))
            cur = args[0]
        elif cmd == "layout":
            s = SLIDE_S
            if args and re.fullmatch(r"[\d.]+", args[-1]):
                s = num(len(args) - 1)
                args = args[:-1]
            names = [a for a in args]
            if names in (["both"], ["all"]):
                names = ["*"]
            elif not names or not all(re.fullmatch(r"[A-Z]", a) for a in names):
                raise SystemExit("%s:%d: layout needs radio letters or both" % (path, n))
            steps.append({"do": "layout", "radios": names, "s": s})
        elif cmd == "color":
            if len(args) != 2 or not re.fullmatch(r"[A-Z]", args[0]):
                raise SystemExit("%s:%d: color needs a radio letter and a color" % (path, n))
            c = COLORS.get(args[1].lower(), args[1])
            if not re.fullmatch(r"#[0-9a-fA-F]{6}", c):
                raise SystemExit("%s:%d: %r: #rrggbb or one of %s" % (path, n, args[1], " ".join(sorted(COLORS))))
            steps.append({"do": "color", "radio": args[0], "color": c})
        elif cmd == "name":
            if len(args) < 2 or not re.fullmatch(r"[A-Z]", args[0]):
                raise SystemExit("%s:%d: name needs a radio letter and a text" % (path, n))
            steps.append({"do": "name", "radio": args[0], "text": " ".join(args[1:])})
        else:
            raise SystemExit("%s:%d: unknown step %r" % (path, n, cmd))
    return steps


def parse_say(raw, radio, path, n):
    """(the words to speak, [{"at": offset in them, "radio", "key", "long"}]) of a say line"""
    text, marks, last = "", [], 0
    for m in MARK.finditer(raw):
        seg = raw[last:m.start()]
        if text.endswith(" ") and seg.startswith(" "):
            seg = seg.lstrip(" ")
        text += seg
        marks.append({"at": len(text), "radio": m.group(2) or radio, "key": key_name(m.group(3), path, n),
                      "long": bool(m.group(1))})
        last = m.end()
    seg = raw[last:]
    if text.endswith(" ") and seg.startswith(" "):
        seg = seg.lstrip(" ")
    text += seg
    lead = len(text) - len(text.lstrip())
    for mk in marks:
        mk["at"] = max(0, mk["at"] - lead)
    return text.strip(), marks


def text_presses(text):
    """[(key, long, wait first, label)]: the presses that type text in a fresh text editor (ABC mode). A digit is a
    long press; # changes the case; wait: the same key as the last letter, so the multi-tap window must pass first"""
    out, mode, last = [], TEXT_UPPER, None
    for ch in text:
        if ch.isdigit():
            out.append((ch, True, False, ch))
            last = None
            continue
        if ch.isalpha() and ch.isascii():
            k = next(i for i, ks in enumerate(TEXT_KEYS) if ch.upper() in ks)
            idx = TEXT_KEYS[k].index(ch.upper())
            want = TEXT_UPPER if ch.isupper() else TEXT_LOWER
        else:
            k = next((i for i, ks in enumerate(TEXT_KEYS[:2]) if ch in ks), None)
            if k is None:
                raise ValueError("can't type %r (letters, digits, space and %s)" % (ch, TEXT_KEYS[1][:-1] + "+#*"))
            idx = TEXT_KEYS[k].index(ch)
            want = mode if mode != TEXT_DIGITS else TEXT_LOWER
        if want != mode:
            for _ in range((want - mode) % 3):
                out.append(("hash", False, False, "# mode"))
            mode, last = want, None
        wait = k == last
        for j in range(idx + 1):
            out.append((str(k), False, wait and j == 0, "space" if ch == " " else ch))
        last = k
    return out


def key_name(k, path, n):
    import rfoundry_debug as R
    k = k.lower()
    if k not in R.ACTIONS:
        raise SystemExit("%s:%d: unknown key %r (keys: %s)" % (path, n, k, " ".join(sorted(R.ACTIONS))))
    return k


def script_radios(steps):
    used = set()
    for st in steps:
        if "radio" in st:
            used.add(st["radio"])
        for mk in st.get("marks", []):
            used.add(mk["radio"])
        if st["do"] == "layout":
            used.update(r for r in st["radios"] if r != "*")
    return used


# --------------------------------------------------------------------------------------------------------- capture

class Shooter:
    """One radio's shots from the row stream (SCREENSHOT format 4, CONFIG_SCREEN_STREAM; tools/screencap.py's
    reader): a frame only counts when it is whole, and key presses go over the same link between its requests"""

    def __init__(self, name, port, out, settle_s):
        import rfoundry_debug as R
        sys.path.insert(0, str(ROOT / "tools"))
        import screencap
        self.R, self.name = R, name
        self.radio = screencap.Radio(port, name, 0.025)
        self.radio.start()
        self.out, self.settle_s = Path(out), settle_s
        self.n = 0
        self.last = None
        end = time.monotonic() + 20
        while self.radio.shown == 0:
            if time.monotonic() > end or not self.radio.is_alive():
                raise SystemExit("radio %s: no whole frame from %s in 20 s (an image with CONFIG_SCREEN_STREAM?)"
                                 % (name, port))
            time.sleep(0.05)

    def grab(self):
        """The last whole frame's safe area as an RGB image (the site's gallery shots are the same area)"""
        img = self.radio.latest()
        w, h, bpp, (it, ib, il, ir), safe = self.radio.geom
        return Image.fromarray(np.ascontiguousarray(img[it:h - ib, il:w - ir]))

    def settled(self, wait=None, quiet=0.4, limit=5.0, before=None, react=0.0):
        """The screen once no new frame has come for quiet seconds (limit: a screen that never settles). With before
        (the screen before a press), first wait up to react seconds for one that differs. (screen, seconds to the
        change or None)"""
        t0 = time.monotonic()
        time.sleep(self.settle_s if wait is None else wait)
        took = None
        if before is not None:
            while True:
                if self.grab().tobytes() != before:
                    took = self.radio.t_shown - t0
                    break
                if time.monotonic() - t0 > react:
                    break
                time.sleep(0.02)
        t1 = time.monotonic()
        while time.monotonic() - self.radio.t_shown < quiet and time.monotonic() - t1 < limit:
            time.sleep(0.03)
        return self.grab(), took

    def save(self, img):
        name = "%s-%04d.png" % (self.name, self.n)
        self.n += 1
        img.save(self.out / name)
        self.last = img.tobytes()
        return name

    def key(self, k, gesture):
        self.radio.call(lambda link: link.key(k, gesture))
        self.radio.call(lambda link: link.wait_keys_idle())     # the press is over before its shot

    def wake(self):
        self.radio.call(lambda link: link.wake())

    def uptime(self):
        """The radio's own clock (s): an emulator may run slower than the wall clock"""
        return int(self.radio.call(lambda link: link.view(["core"])["ms"])) / 1000

    def radio_sleep(self, s):
        """Wait s seconds of the radio's time"""
        end = self.uptime() + s
        while True:
            left = end - self.uptime()
            if left <= 0:
                return
            time.sleep(min(0.25, left))

    def close(self):
        self.radio.running = False
        self.radio.join(2)


def parse_ports(ports):
    """{letter: port} from --port PORT or --port X=PORT (A, B, ... in order when no letter is given)"""
    out = {}
    for i, p in enumerate(ports):
        m = re.match(r"^([A-Z])=(.+)$", p)
        name, port = (m.group(1), m.group(2)) if m else (string.ascii_uppercase[i], p)
        if name in out:
            raise SystemExit("--port: radio %s given twice" % name)
        out[name] = port
    return out


def capture(steps, ports, out, settle_s, dwell, react):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    missing = sorted(script_radios(steps) - set(ports))
    if missing:
        raise SystemExit("the script uses radio %s, with no --port %s=..." % (", ".join(missing), missing[0]))
    shooters = {name: Shooter(name, port, out, settle_s) for name, port in sorted(ports.items())}
    events = []
    for name, sh in shooters.items():
        try:
            sh.wake()
        except sh.R.DebugLinkError:
            pass
        events.append({"do": "shot", "radio": name, "png": sh.save(sh.settled(0.3)[0])})
    print("the starting screens: %s" % ", ".join(shooters))

    def others(but):
        """Any other radio's screen that changed (what the press led to on them), saved as shots"""
        for name, sh in shooters.items():
            if name != but:
                img = sh.grab()
                if img.tobytes() != sh.last:
                    events.append({"do": "shot", "radio": name, "png": sh.save(img)})

    def press(r, k, long_, i, quiet=0.4):
        sh = shooters[r]
        before = sh.last
        sh.key(k, sh.R.LONG if long_ else sh.R.PRESS)
        img, took = sh.settled(0.05, before=before, react=react, quiet=quiet)
        png = sh.save(img)
        print("step %d: %s%s %s -> %s (%s)" % (i, r + ": " if len(shooters) > 1 else "", "long" if long_ else "press",
                                             k, png, "no change in %.1f s" % react if took is None
                                             else "changed after %.2f s" % took))
        return png
    for i, st in enumerate(steps, 1):
        do = st["do"]
        if do in ("press", "long", "type"):
            keys = st["keys"] if do == "type" else [st["key"]]
            for k in keys:
                png = press(st["radio"], k, do == "long", i)
                d = st["dwell"] if st["dwell"] >= 0 else dwell
                events.append({"do": "long" if do == "long" else "press", "radio": st["radio"], "key": k, "png": png,
                               "dwell": d})
                others(st["radio"])
        elif do == "text":
            sh = shooters[st["radio"]]
            for k, long_, wait, label in text_presses(st["text"]):
                if wait:
                    sh.radio_sleep(TEXT_WAIT_S)
                # the next press of a letter must come within the editor's window: a shot as soon as it shows
                png = press(st["radio"], k, long_, i, quiet=0.0)
                events.append({"do": "long" if long_ else "press", "radio": st["radio"], "key": k, "png": png,
                               "dwell": st["dwell"] * (2 if wait else 1), "label": label})
            others(st["radio"])
        elif do == "say":
            ev = dict(st, marks=[])
            events.append(ev)
            for mk in st["marks"]:
                ev["marks"].append(dict(mk, png=press(mk["radio"], mk["key"], mk["long"], i)))
                others(mk["radio"])
            if not st["marks"]:
                print("step %d: say" % i)
        elif do in ("sleep", "shot"):
            if do == "sleep":
                next(iter(shooters.values())).radio_sleep(st["s"])
            for name, sh in shooters.items():
                img = sh.settled(0.05)[0]
                if img.tobytes() != sh.last:
                    events.append({"do": "shot", "radio": name, "png": sh.save(img)})
            print("step %d: %s" % (i, do))
        elif do == "watch":
            clock = next(iter(shooters.values()))
            t0, u0 = time.monotonic(), clock.uptime()
            frames = []
            seen = {name: sh.radio.shown for name, sh in shooters.items()}
            while clock.uptime() - u0 < st["s"]:        # the radio's seconds (an emulator may run slow)
                time.sleep(st["every"])
                for name, sh in shooters.items():
                    if sh.radio.shown != seen[name]:
                        seen[name] = sh.radio.shown
                        img = sh.grab()
                        if img.tobytes() != sh.last:
                            frames.append({"at": round(max(0.0, sh.radio.t_shown - t0), 3), "radio": name,
                                           "png": sh.save(img)})
            ratio = (clock.uptime() - u0) / max(1e-3, time.monotonic() - t0)    # radio s per wall s
            for f in frames:
                f["at"] = round(f["at"] * ratio, 3)
            frames.sort(key=lambda f: f["at"])
            events.append({"do": "watch", "s": st["s"], "frames": frames})
            print("step %d: watch %.1f s, %d changes (the radio's clock ran at %.2fx)" % (i, st["s"], len(frames),
                                                                                       ratio))
        else:
            events.append(dict(st))
    for sh in shooters.values():
        sh.close()
    (out / "timeline.json").write_text(json.dumps({"version": 2, "board": "dm32", "radios": sorted(shooters),
                                                   "events": events}, indent=1))
    print("%d shots in %s" % (sum(sh.n for sh in shooters.values()), out))


# ---------------------------------------------------------------------------------------------------------- render

class Timeline:
    """When everything happens in the video. screens {radio: [(t, png)]}, captions [(t, text)], presses
    [(t, radio, key, up_after, long)], clicks [(t, radio, gain)], said [(t, Clip)], layouts [(t, [radios], s)],
    names {radio: text}, length"""

    def __init__(self, events, radios, lead, tail, voices=None, fits=None):
        self.screens = {r: [] for r in radios}
        self.captions, self.presses, self.clicks, self.said = [], [], [], []
        self.layouts = [(0.0, list(radios), 0.0)]
        self.names = {}
        self.sides = {r: SIDES[r] for r in radios if r in SIDES}
        t, end = 0.0, 0.0
        started = False
        caption = None

        def key_press(tp, r, key, long_, png, label=None):
            up = LONG_S if long_ else PRESS_S
            self.presses.append((tp, r, key, up, long_, label))
            self.clicks.extend([(tp, r, 1.0), (tp + up, r, 0.35)])
            self.screens[r].append((tp + up, png))
            return tp + up
        for ev in events:
            do = ev["do"]
            r = ev.get("radio", "A")
            if do == "color":           # the radio's look for the whole video
                self.sides[r] = ev["color"]
                continue
            if do in ("layout", "name", "caption") and not started:
                if do == "layout":      # the picture the video opens on: no slide
                    show = self.show(ev, radios)
                    self.layouts[0] = (0.0, show, 0.0)
                elif do == "name":
                    self.names[r] = ev["text"]
                else:
                    caption = ev["text"] or None
                    self.captions.append((0.0, caption))
                continue
            if do != "shot" and not started:
                t += lead           # the starting screens, alone for a moment
                started = True
            if do == "shot":
                if ev.get("png"):
                    self.screens[r].append((t, ev["png"]))
            elif do in ("press", "long"):
                t = key_press(t, r, ev["key"], do == "long", ev["png"], ev.get("label")) + ev["dwell"]
            elif do == "caption":
                caption = ev["text"] or None
                self.captions.append((t, caption))
            elif do == "pause":
                t += ev["s"]
            elif do == "watch":
                for f in ev["frames"]:
                    self.screens[f.get("radio", "A")].append((t + f["at"], f["png"]))
                t += ev["s"]
            elif do == "layout":
                self.layouts.append((t, self.show(ev, radios), ev["s"]))
            elif do == "name":
                self.names[r] = ev["text"]
            elif do == "say":
                clip = voices[ev["text"]]
                self.said.append((t, clip))
                last = t
                for mk in ev["marks"]:
                    tp = max(t + clip.time_at(mk["at"]), last + PRESS_GAP if last > t else t)
                    last = key_press(tp, mk.get("radio", "A"), mk["key"], mk["long"], mk["png"])
                if fits:
                    for at_, line in clip.lines(fits):
                        self.captions.append((t + at_, line))
                    self.captions.append((t + clip.duration, caption))
                end = max(end, t + clip.duration)
                t = max(t, last) if ev.get("nowait") else max(t + clip.duration + SAY_GAP, last + 0.6)
        self.captions.sort(key=lambda c: c[0])
        for seq in self.screens.values():
            seq.sort(key=lambda s: s[0])
        self.length = max(t + tail, end + 0.5)

    @staticmethod
    def show(ev, radios):
        show = list(radios) if ev["radios"] == ["*"] else [x for x in radios if x in ev["radios"]]
        if not show:
            raise SystemExit("layout %s: no such radio in the capture (%s)" % (" ".join(ev["radios"]), " ".join(radios)))
        return show

    def shown(self):
        """Whether two or more radios are ever in the picture at once"""
        return max(len(show) for _, show, _ in self.layouts)


class Clip:
    """A spoken say line: its samples (at RATE) and when each word starts"""

    def __init__(self, text, wav, meta):
        with wave.open(str(wav)) as w:
            rate = w.getframerate()
            x = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64) / 32768
        self.samples = resample(x, rate)
        self.duration = len(self.samples) / RATE
        self.text = text
        self.starts = []        # (offset in text, start s) of each word Kokoro timed, in order
        pos = 0
        for word, start, _ in meta.get("words", []):
            if not any(c.isalnum() for c in word):
                continue
            i = text.find(word, pos)
            if i < 0:
                continue
            self.starts.append((i, start))
            pos = i + len(word)

    def time_at(self, offset):
        """When the word at or after offset in the text starts (by its share of the text when it wasn't timed)"""
        for i, start in self.starts:
            if i >= offset:
                return start
        return self.duration * offset / max(1, len(self.text))

    def lines(self, fits):
        """[(start s, text)]: the text cut into subtitle lines that fit, each shown from its first word"""
        out, line, line_at = [], "", 0
        for m in re.finditer(r"\S+", self.text):
            word = m.group(0)
            if line and not fits(line + " " + word):
                out.append((self.time_at(line_at), line))
                line, line_at = word, m.start()
            else:
                if not line:
                    line_at = m.start()
                line = (line + " " + word) if line else word
        if line:
            out.append((self.time_at(line_at), line))
        return out


def resample(x, rate):
    """x at rate -> RATE (a windowed-sinc low-pass for a whole-number ratio, else linear)"""
    if rate == RATE:
        return x
    if RATE % rate == 0:
        n = RATE // rate
        up = np.zeros(len(x) * n)
        up[::n] = x
        k = np.arange(-24 * n, 24 * n + 1)
        return np.convolve(up, np.sinc(k / n) * np.hamming(len(k)), "same")
    t = np.arange(int(len(x) * RATE / rate)) * rate / RATE
    return np.interp(t, np.arange(len(x)), x)


def voices_for(events, take, args):
    """{text: Clip} for every say line, speaking the ones not in TAKE/voice yet"""
    lines = sorted(set(ev["text"] for ev in events if ev["do"] == "say"))
    if not lines:
        return {}
    cache = Path(take) / "voice"
    cache.mkdir(exist_ok=True)
    ids = {}
    for text in lines:
        h = hashlib.sha1(("kokoro|%s|%s|%g|%s" % (args.voice, args.lang, args.speed, text)).encode()).hexdigest()
        ids[text] = h[:16]
    todo = [{"id": ids[t], "text": t} for t in lines if not (cache / (ids[t] + ".wav")).exists()]
    if todo:
        speak(todo, cache, args)
    out = {}
    for text in lines:
        meta_path = cache / (ids[text] + ".json")
        meta = json.loads(meta_path.read_text()) if meta_path.exists() else {}
        out[text] = Clip(text, cache / (ids[text] + ".wav"), meta)
    return out


def speak(todo, cache, args):
    helper = Path(__file__).resolve().parent / "kokoro_tts.py"
    req = json.dumps({"voice": args.voice, "lang": args.lang, "speed": args.speed, "lines": todo}).encode()
    print("speaking %d line%s with Kokoro (%s)..." % (len(todo), "" if len(todo) == 1 else "s", args.voice))
    if args.tts_ssh:
        ssh = shlex.split(args.tts_ssh)
        d = shlex.quote(args.tts_dir)
        with open(helper, "rb") as f:
            subprocess.run(ssh + ["mkdir -p %s && cat > %s/kokoro_tts.py" % (d, d)], stdin=f, check=True)
        cmd = ssh + ["%s %s/kokoro_tts.py" % (shlex.quote(args.tts_python or "python3"), d)]
    else:
        cmd = [args.tts_python or sys.executable, str(helper)]
    r = subprocess.run(cmd, input=req, stdout=subprocess.PIPE)
    if r.returncode:
        raise SystemExit("kokoro_tts.py failed (%d)%s" % (r.returncode, "" if args.tts_ssh else
                         ": is kokoro installed for this Python? Or run it elsewhere with --tts-ssh"))
    want = set(x["id"] + ext for x in todo for ext in (".wav", ".json"))
    with tarfile.open(fileobj=io.BytesIO(r.stdout), mode="r:") as tar:
        for m in tar.getmembers():
            if m.isfile() and m.name in want:         # plain names we asked for, nothing else
                (cache / m.name).write_bytes(tar.extractfile(m).read())


def at(seq, t):
    """The last entry of seq [(t, v)] at or before t"""
    v = None
    for ts, val in seq:
        if ts > t + 1e-9:
            break
        v = val
    return v


def find_font(bold, size):
    for p in (["/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
               "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"] if bold else
              ["/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
               "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"]):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    try:
        return ImageFont.load_default(size=size)
    except TypeError:
        return ImageFont.load_default()


def mix(a, b, f):
    return tuple(int(round(x + (y - x) * f)) for x, y in zip(a, b))


def smooth(p):
    p = min(1.0, max(0.0, p))
    return p * p * (3 - 2 * p)


def recolor(text, color):
    """The drawing with its side panels (the "green" gradient) in color: that at the light edge, darker at the other
    (the drawing's own shade ratio)"""
    rgb = hex_rgb(color)
    dark = "#%02x%02x%02x" % tuple(int(v * 0.62) for v in rgb)
    stops = '<stop offset="0" stop-color="%s"/><stop offset="1" stop-color="%s"/>' % (color, dark)
    out, n = SIDE_GRADIENT.subn(lambda m: m.group(1) + stops + m.group(3), text, count=1)
    if not n:
        print("note: the drawing has no \"green\" gradient: its sides keep their color", file=sys.stderr)
    return out


class Drawing:
    """The radio drawing at a size where the screen is shot pixels x scale, cropped, and one radio's face on it: the
    drawing with a screen shot in it and its pressed keys lit"""

    def __init__(self, svg, shot_size, scale, crop, accent, sides=None):
        import svg_keys
        text = Path(svg).read_text(encoding="utf-8")
        if sides:
            text = recolor(text, sides)
        vb = svg_keys.viewbox(text)
        self.keys = svg_keys.key_boxes(text)
        m = re.search(r"<rect\b[^>]*\bid=\"screen\"[^>]*/>", text)
        if not m:
            raise SystemExit("%s: no <rect id=\"screen\"/>" % svg)
        num = lambda k: float(re.search(r"\b%s=\"([-\d.]+)\"" % k, m.group(0)).group(1))
        sx, sy, sw = num("x"), num("y"), num("width")
        self.scr_size = (int(round(shot_size[0] * scale)), int(round(shot_size[1] * scale)))
        width = int(round(vb[2] * self.scr_size[0] / sw))
        with tempfile.TemporaryDirectory() as tmp:
            png, src = os.path.join(tmp, "radio.png"), os.path.join(tmp, "radio.svg")
            Path(src).write_text(text, encoding="utf-8")
            subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-width", str(width), "-i", src,
                            "-frames:v", "1", png], check=True)
            img = Image.open(png).convert("RGBA")
        k = self.k = img.width / vb[2]
        y0, y1 = crop if crop else (vb[1], vb[1] + vb[3])
        top = int(round((y0 - vb[1]) * k))
        self.img = img.crop((0, top, img.width, int(round((y1 - vb[1]) * k))))
        self.w, self.h = self.img.size
        self.origin = (vb[0], y0)
        self.scr_at = (int(round((sx - vb[0]) * k)), int(round((sy - y0) * k)))
        self.accent = accent
        self.shots = {}

    def box(self, key):
        b = self.keys.get(DRAWN.get(key, key))
        if not b:
            return None
        k, (vx, vy) = self.k, self.origin
        return ((b[0] - vx) * k, (b[1] - vy) * k, (b[2] - vx) * k, (b[3] - vy) * k)

    def shot(self, d, png):
        if png not in self.shots:
            im = Image.open(Path(d) / png).convert("RGB")
            up = max(1, math.ceil(self.scr_size[0] / im.width))
            im = im.resize((im.width * up, im.height * up), RS.NEAREST)
            if im.size != self.scr_size:
                im = im.resize(self.scr_size, RS.LANCZOS)
            self.shots[png] = im
        return self.shots[png]

    def face(self, d, png, lit):
        """RGBA: the drawing with png in its screen; lit: [(key, light 0..1, ripple 0..1 or None)]"""
        im = self.img.copy()
        if png:
            im.paste(self.shot(d, png), self.scr_at)
        for key, light, ripple in lit:
            b = self.box(key)
            if not b:
                continue
            layer = Image.new("RGBA", im.size, (0, 0, 0, 0))
            dr = ImageDraw.Draw(layer)
            rad = int(16 * self.k)
            a = self.accent
            if light > 0:
                g = 3 * self.k
                dr.rounded_rectangle([b[0] - g, b[1] - g, b[2] + g, b[3] + g], radius=rad,
                                     fill=a + (int(120 * light),), outline=a + (int(255 * light),),
                                     width=max(2, int(3 * self.k)))
            if ripple is not None and 0 <= ripple < 1:
                g = (4 + 30 * ripple) * self.k
                dr.rounded_rectangle([b[0] - g, b[1] - g, b[2] + g, b[3] + g], radius=rad + int(g),
                                     outline=a + (int(200 * (1 - ripple) ** 1.5),), width=max(2, int(2.5 * self.k)))
            im = Image.alpha_composite(im, layer)
        return im


class Scene:
    """The video frame: the radios in their places (sliding between layouts), their labels, the caption"""

    def __init__(self, svg, shot_size, scale, crop, size, bg, accent, radios, tl):
        n_side = tl.shown()
        has_names = bool(tl.names)
        for attempt in range(2):
            self.drawing = Drawing(svg, shot_size, scale, crop, accent)
            self.f_cap = find_font(True, max(14, int(21 * scale)))
            self.f_key = find_font(True, max(12, int(18 * scale)))
            self.f_name = find_font(False, max(12, int(17 * scale)))
            self.margin = int(24 * scale)
            self.gap = 2 * self.margin
            dw, dh = self.drawing.w, self.drawing.h
            self.name_h = int(self.f_name.size * 1.5) if has_names else 0
            self.key_h = int(self.f_key.size * 2.0)
            cap_h = int(self.f_cap.size * 1.6)
            cw = n_side * dw + (n_side - 1) * self.gap + 2 * self.margin
            ch = self.margin + dh + self.margin // 2 + self.name_h + self.key_h + cap_h + self.margin // 2
            if not size or (cw <= size[0] and ch <= size[1]) or attempt:
                break
            scale *= min(size[0] / cw, size[1] / ch) * 0.995
        W, H = size if size else (cw + (cw & 1), ch + (ch & 1))
        self.W, self.H, self.bg, self.accent = W, H, bg, accent
        self.radios = radios
        self.top = (H - ch) // 2 + self.margin
        self.name_y = self.top + dh + self.margin // 2
        self.key_y = self.name_y + self.name_h
        self.cap_y = self.key_y + self.key_h
        self.faces = {}
        self.scale = scale
        looks = {}
        self.drawings = {}
        for r in radios:
            c = tl.sides.get(r)
            if c not in looks:
                looks[c] = self.drawing if c is None else Drawing(svg, shot_size, scale, crop, accent, c)
            self.drawings[r] = looks[c]

    def fits(self, text):
        return self.f_cap.getlength(text) <= self.W - 2 * self.margin

    def places(self, show):
        """{radio: (x, alpha)} with show side by side in the middle and the rest off the edges"""
        dw = self.drawing.w
        total = len(show) * dw + (len(show) - 1) * self.gap
        x0 = (self.W - total) / 2
        out = {}
        first = self.radios.index(show[0])
        for r in self.radios:
            if r in show:
                out[r] = (x0 + show.index(r) * (dw + self.gap), 1.0)
            else:
                out[r] = (-dw - self.gap if self.radios.index(r) < first else self.W + self.gap, 0.0)
        return out

    def place_at(self, tl, t):
        cur = self.places(tl.layouts[0][1])
        for ts, show, s in tl.layouts[1:]:
            if ts > t + 1e-9:
                break
            new = self.places(show)
            p = smooth((t - ts) / s) if s > 0 else 1.0
            cur = {r: (cur[r][0] + (new[r][0] - cur[r][0]) * p, cur[r][1] + (new[r][1] - cur[r][1]) * p)
                   for r in self.radios}
        return {r: (int(round(x)), round(a, 2)) for r, (x, a) in cur.items()}

    def frame(self, d, state):
        """state: (caption, ((radio, x, alpha, png, lit, label, name), ...))"""
        caption, radios = state
        im = Image.new("RGB", (self.W, self.H), self.bg)
        dr = ImageDraw.Draw(im)
        dw = self.drawing.w
        for r, x, alpha, png, lit, label, name in radios:
            if alpha <= 0 or x >= self.W or x + dw <= 0:
                continue
            key = (r, png, lit)
            if key not in self.faces:
                if len(self.faces) > 64:
                    self.faces.clear()
                self.faces[key] = self.drawings[r].face(d, png, lit)
            face = self.faces[key]
            mask = face.getchannel("A")
            if alpha < 1:
                mask = mask.point(lambda v: int(v * alpha))
            im.paste(face, (x, self.top), mask)
            cx = x + dw // 2
            if name:
                dr.text((cx, self.name_y), name, font=self.f_name, fill=mix(self.bg, (200, 200, 200), alpha),
                        anchor="mt")
            if label and label[1] > 0:
                text, f = label
                f *= alpha
                tb = dr.textbbox((cx, self.key_y), text, font=self.f_key, anchor="mt")
                p = self.f_key.size // 2
                dr.rounded_rectangle([tb[0] - p, tb[1] - p // 2, tb[2] + p, tb[3] + p // 2], radius=p,
                                     fill=mix(self.bg, self.accent, 0.85 * f))
                dr.text((cx, self.key_y), text, font=self.f_key, fill=mix(self.bg, (20, 20, 20), f), anchor="mt")
        if caption:
            dr.text((self.W // 2, self.cap_y), caption, font=self.f_cap, fill=(240, 240, 240), anchor="mt")
        return im

    def state(self, tl, t):
        place = self.place_at(tl, t)
        lit = {r: [] for r in self.radios}
        label = {}
        for tp, r, key, up, long_, typed in tl.presses:
            dt = t - tp
            if dt < 0:
                break
            if dt < up + FADE_S:
                light = min(1.0, dt / 0.04) if dt < up else 1 - (dt - up) / FADE_S
                ripple = dt / RIPPLE_S if dt < RIPPLE_S else \
                    ((dt - up) / RIPPLE_S if long_ and up <= dt < up + RIPPLE_S else None)
                lit[r].append((key, round(light, 3), None if ripple is None else round(ripple, 3)))
            name = LABEL.get(DRAWN.get(key, key), key.upper() if len(key) > 1 else key)
            if dt < up + LABEL_S:
                f = 1.0 if dt < up + LABEL_S - 0.25 else (up + LABEL_S - dt) / 0.25
                label[r] = (("Typing  " + typed) if typed else ("Long press  " if long_ else "") + name, round(f, 2))
            else:
                label.pop(r, None)
        radios = tuple((r, place[r][0], place[r][1], at(tl.screens[r], t), tuple(lit[r]), label.get(r),
                        tl.names.get(r)) for r in self.radios)
        return at(tl.captions, t), radios

    def pan(self, tl, r, t):
        """0 (left) .. 1 (right): where radio r is at t"""
        x, _ = self.place_at(tl, t)[r]
        return min(1.0, max(0.0, (x + self.drawing.w / 2) / self.W))


def click_sound():
    n = int(0.04 * RATE)
    t = np.arange(n) / RATE
    rng = np.random.default_rng(7)
    noise = np.diff(rng.standard_normal(n + 1)) * np.exp(-t / 0.0012)
    tick = np.sin(2 * np.pi * 3400 * t) * np.exp(-t / 0.0035)
    body = np.sin(2 * np.pi * 220 * t) * np.exp(-t / 0.007)
    c = 0.3 * noise + 0.8 * tick + 0.5 * body
    return c / np.abs(c).max()


def write_audio(path, tl, scene, volume, voice_volume):
    """Stereo: the voice in the middle, each click toward its radio"""
    out = np.zeros((int(tl.length * RATE) + RATE, 2), dtype=np.float64)
    for t, clip in tl.said:
        i = int(t * RATE)
        x = clip.samples[:len(out) - i]
        out[i:i + len(x)] += (x * voice_volume)[:, None]
    c = click_sound()
    for t, r, g in tl.clicks:
        if any(ts <= t < ts + clip.duration for ts, clip in tl.said):
            g *= DUCK
        p = scene.pan(tl, r, t)
        i = int(t * RATE)
        x = c[:len(out) - i] * g * volume
        out[i:i + len(x), 0] += x * min(1.0, 2 * (1 - p))
        out[i:i + len(x), 1] += x * min(1.0, 2 * p)
    pcm = (np.clip(out, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm.tobytes())


def resay(events, steps, path):
    """events with each say line's words (and nowait) from steps, an edited script: the same keys, line by line"""
    new = [st for st in steps if st["do"] == "say"]
    old = [ev for ev in events if ev["do"] == "say"]
    if len(new) != len(old):
        raise SystemExit("%s has %d say lines, the capture %d: capture again" % (path, len(new), len(old)))
    keys = lambda marks: [(m.get("radio", "A"), m["key"], m["long"]) for m in marks]
    out, it = [], iter(new)
    for ev in events:
        if ev["do"] == "say":
            st = next(it)
            if keys(st["marks"]) != keys(ev["marks"]):
                raise SystemExit("%s: say %r presses other keys than the capture's: capture again" % (path, st["text"]))
            ev = dict(ev, text=st["text"], nowait=st["nowait"],
                      marks=[dict(m, at=n["at"]) for m, n in zip(ev["marks"], st["marks"])])
        out.append(ev)
    return out


def render(take, out, args):
    take = Path(take)
    tl_json = json.loads((take / "timeline.json").read_text())
    events = tl_json["events"]
    radios = tl_json.get("radios", ["A"])
    if args.resay:
        steps = parse_script(args.resay)
        events = resay(events, steps, args.resay)
        # the radios' names and colors are the script's too (they need no shots); the rest needs a new capture
        looks = [dict(st) for st in steps if st["do"] in ("name", "color")]
        if looks:
            events = looks + [ev for ev in events if ev["do"] not in ("name", "color")]
    first = next((ev["png"] for ev in events if ev["do"] == "shot" and ev.get("png")), None)
    if not first:
        raise SystemExit("%s: no shots" % take)
    shot_size = Image.open(take / first).size
    size = tuple(int(v) for v in args.size.lower().split("x")) if args.size else None
    crop = tuple(float(v) for v in args.crop.split(":")) if args.crop else None
    voices = voices_for(events, take, args)
    plan = Timeline(events, radios, args.lead, args.tail, voices)      # the layouts, before the picture's size
    scene = Scene(args.svg, shot_size, args.scale, crop, size, hex_rgb(args.bg), hex_rgb(args.accent), radios, plan)
    tl = Timeline(events, radios, args.lead, args.tail, voices, scene.fits if args.subtitles else None)
    if args.still is not None:
        scene.frame(take, scene.state(tl, args.still)).save(out)
        print("%s: the frame at %.2f s (%dx%d)" % (out, args.still, scene.W, scene.H))
        return
    with tempfile.TemporaryDirectory() as tmp:
        wav = Path(tmp) / "sound.wav"
        write_audio(wav, tl, scene, args.volume, args.voice_volume)
        cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
               "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (scene.W, scene.H), "-r", str(FPS), "-i", "-",
               "-i", str(wav), "-map", "0:v", "-map", "1:a",
               "-c:v", "libx264", "-preset", "veryfast", "-tune", "stillimage", "-crf", str(args.crf),
               "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "192k", "-t", "%.3f" % tl.length,
               "-movflags", "+faststart", str(out)]
        if hasattr(os, "nice"):
            cmd = ["nice", "-n", "10"] + cmd
        ff = subprocess.Popen(cmd, stdin=subprocess.PIPE)
        last_state, last = None, None
        try:
            for i in range(int(math.ceil(tl.length * FPS))):
                st = scene.state(tl, i / FPS)
                if st != last_state:
                    last = scene.frame(take, st).tobytes()
                    last_state = st
                ff.stdin.write(last)
        finally:
            ff.stdin.close()
            rc = ff.wait()
        if rc:
            raise SystemExit("ffmpeg failed (%d)" % rc)
    print("%s: %.1f s, %dx%d, %d radio%s, %d presses, %d voice lines" % (
        out, tl.length, scene.W, scene.H, len(radios), "" if len(radios) == 1 else "s", len(tl.presses), len(tl.said)))


def hex_rgb(s):
    s = s.lstrip("#")
    return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    cap_args = argparse.ArgumentParser(add_help=False)
    cap_args.add_argument("script")
    cap_args.add_argument("--port", required=True, action="append",
                          help="a radio's programming cable (or socket://host:port); X=PORT names it radio X, and "
                               "again for each radio (A, B, ... in order without names)")
    cap_args.add_argument("--out", required=True, help="a folder for the shots and timeline.json")
    cap_args.add_argument("--settle", type=float, default=0.3, help="seconds before the first shot (sleep, shot)")
    cap_args.add_argument("--react", type=float, default=2.0,
                          help="seconds to wait for a press to change the screen (a press that changes nothing waits "
                               "this long)")
    cap_args.add_argument("--dwell", type=float, default=1.2, help="seconds each new screen shows (press, long)")
    ren_args = argparse.ArgumentParser(add_help=False)
    ren_args.add_argument("--svg", default=str(DRAWING), help="the radio drawing (default: the site's dm32.svg)")
    ren_args.add_argument("--scale", type=float, default=2, help="video pixels per screen pixel (default 2)")
    ren_args.add_argument("--crop", default="395:1260",
                          help="the drawing's rows to show, in its units (default 395:1260: the screen and every key; "
                               "395:965 the screen and the navigation keys; 0:1580 all of it)")
    ren_args.add_argument("--size", help="WxH: the frame (e.g. 1920x1080); the picture is scaled down to fit it")
    ren_args.add_argument("--bg", default="#15171a")
    ren_args.add_argument("--accent", default="#ffb52e", help="the pressed key's light and the label")
    ren_args.add_argument("--lead", type=float, default=1.0, help="seconds on the first screen")
    ren_args.add_argument("--tail", type=float, default=1.5, help="seconds on the last screen")
    ren_args.add_argument("--volume", type=float, default=0.5, help="the click's level, 0-1")
    ren_args.add_argument("--crf", type=int, default=18)
    ren_args.add_argument("--still", type=float, help="write the frame at this time (s) as a PNG instead")
    ren_args.add_argument("--voice", default="bf_emma",
                          help="the Kokoro voice (British English: bf_emma, the best trained; male: bm_george, bm_fable, "
                               "bm_lewis, bm_daniel)")
    ren_args.add_argument("--lang", default="b", help="Kokoro's language: b British English, a American")
    ren_args.add_argument("--speed", type=float, default=0.93,
                          help="the voice's speed (Kokoro's own: the pitch stays; default 0.93, Emma a little slower)")
    ren_args.add_argument("--voice-volume", type=float, default=1.0)
    ren_args.add_argument("--script", dest="resay", help="(render) the say lines' words, names and colors from this edited script")
    ren_args.add_argument("--subtitles", action="store_true", default=True,
                          help="the spoken words as the caption while spoken (the default)")
    ren_args.add_argument("--no-subtitles", dest="subtitles", action="store_false", help="no subtitles")
    ren_args.add_argument("--tts-ssh", help="run Kokoro over this ssh command (e.g. \"ssh vm\"), not here")
    ren_args.add_argument("--tts-python", help="the Python with kokoro (default: this one, or python3 over ssh)")
    ren_args.add_argument("--tts-dir", default="/tmp/radiovideo-tts", help="where the helper goes over ssh")
    sub.add_parser("capture", parents=[cap_args], help="drive the radios and save a shot a step")
    p = sub.add_parser("render", parents=[ren_args], help="compose a capture into a video")
    p.add_argument("take")
    p.add_argument("--out", required=True, help="the video (.mp4), or a PNG with --still")
    p = sub.add_parser("run", parents=[cap_args, ren_args], help="capture, then render")
    p.add_argument("--video", required=True)
    a = ap.parse_args()
    if a.cmd in ("capture", "run"):
        capture(parse_script(a.script), parse_ports(a.port), a.out, a.settle, a.dwell, a.react)
    if a.cmd == "render":
        render(a.take, a.out, a)
    elif a.cmd == "run":
        render(a.out, a.video, a)


if __name__ == "__main__":
    main()
