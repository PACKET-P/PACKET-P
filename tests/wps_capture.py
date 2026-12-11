#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Capture real WPS sessions for the WhatsPac client's tests (docs/WHATSPAC-PLAN.md phase 1).

Starts WPS (github.com/k-ahn2/wps, MIT; WPS_DIR, tested at 5fd2305) with tests/wps/env.json and channels.json, talks to
it over its own TCP port as two users (T3EST, the radio's side, and M8ABC, another user), and saves the raw bytes WPS
sent T3EST in each scenario to tests/wps/fixtures/NAME.bin: exactly the application stream a client sees after the
node has connected it (the node adds nothing in TRANS mode). Prints each frame's type and size, plain or compressed,
and the largest.
  WPS_DIR=/path/to/wps python3 tests/wps_capture.py [OUTDIR]"""
import base64, json, os, shutil, socket, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
WPS_DIR = os.environ.get("WPS_DIR", os.path.join(HERE, "..", "ref", "wps"))	# tools/fetch-refs.sh wps
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "wps", "fixtures")
PORT = json.load(open(os.path.join(HERE, "wps", "env.json")))["socketTcpPort"]


def start_wps():
    work = tempfile.mkdtemp(prefix="wps-")
    for f in os.listdir(WPS_DIR):
        if f.endswith(".py"):
            shutil.copy(os.path.join(WPS_DIR, f), work)
    shutil.copytree(os.path.join(WPS_DIR, "bots"), os.path.join(work, "bots"))
    for f in ("env.json", "channels.json"):
        shutil.copy(os.path.join(HERE, "wps", f), work)
    env = dict(os.environ, PYTHONPATH=os.path.join(HERE, "wps", "stub"))
    p = subprocess.Popen([sys.executable, "wps.py"], cwd=work, env=env, stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(100):
        try:
            socket.create_connection(("127.0.0.1", PORT), timeout=0.2).close()
            return p, work
        except OSError:
            time.sleep(0.1)
    p.kill()
    raise SystemExit("WPS didn't start")


def frames(raw):
    """The frames in a received stream: (kind, raw line, JSON text)"""
    out = []
    for line in raw.replace(b"\r\n", b"\r").split(b"\r"):
        if not line:
            continue
        for d in (b"\xc3\x80", b"\xc0"):
            if line.startswith(d) and line.endswith(d) and len(line) > 2 * len(d):
                out.append(("z", line, zlib.decompress(base64.b64decode(line[len(d):-len(d)])).decode()))
                break
        else:
            out.append(("p", line, line.decode()))
    return out


class Client:
    def __init__(self, call):
        self.call = call
        self.s = socket.create_connection(("127.0.0.1", PORT))
        self.s.settimeout(0.1)
        self.s.sendall((call + "\r\n").encode())	# the node's first line: the callsign alone
        time.sleep(0.5)
        self.buf = b""
        self.lm = self.lhts = 0
        self.lp = {}

    def send(self, obj):
        self.s.sendall((json.dumps(obj, separators=(",", ":")) + "\r\n").encode())

    def quiet(self, t=1.5):
        """Everything WPS sends until it has said nothing for t seconds"""
        got, last = b"", time.time()
        while time.time() - last < t:
            try:
                d = self.s.recv(65536)
            except socket.timeout:
                continue
            if not d:
                break
            got += d
            last = time.time()
        for _, _, j in frames(got):
            self.track(json.loads(j))
        return got

    def track(self, o):
        t = o.get("t")
        msgs = o.get("m") if t == "mb" else [o] if t == "m" else []
        for m in msgs:
            self.lm = max(self.lm, m.get("ts", 0))
        posts = o.get("p") if t == "cpb" else [o] if t == "cp" else []
        for p in posts:
            cid = p.get("cid", o.get("cid"))	# a batch's posts take the batch's cid
            self.lp[cid] = max(self.lp.get(cid, 0), p.get("ts", 0))
        for h in o.get("h", []) if t == "he" else []:
            self.lhts = max(self.lhts, h.get("ts", 0), h.get("ls", 0))

    def connect_obj(self, fresh=False):
        cc = [] if fresh else [{"cid": c, "lp": ts, "le": 0, "led": 0} for c, ts in sorted(self.lp.items())]
        return {"t": "c", "n": "Tester" if self.call == "T3EST" else "Alfred", "c": self.call, "lm": 0 if fresh else self.lm,
                "le": 0, "led": 0, "lhts": 0 if fresh else self.lhts, "lcts": 0, "v": "0.1.0", "cc": cc}

    def close(self):
        self.s.close()


sizes = []


def save(name, raw):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name + ".bin"), "wb") as f:
        f.write(raw)
    print(f"== {name}: {len(raw)} bytes")
    for kind, line, j in frames(raw):
        t = json.loads(j).get("t")
        sizes.append((len(j), len(line), kind, t, name))
        print(f"   {kind} t={t:<6} wire {len(line):5}  json {len(j):5}")


def main():
    wps, work = start_wps()
    now = int(time.time())
    try:
        a = Client("T3EST")
        a.send(a.connect_obj(fresh=True))
        save("first_connect", a.quiet(2.5))
        a.send({"t": "chl", "lcts": 0})
        save("chl", a.quiet())
        a.send({"t": "ue", "c": "T3EST"})
        save("ue_self", a.quiet())

        b = Client("M8ABC")
        b.send(b.connect_obj(fresh=True))
        b.quiet(2.5)
        save("presence", a.quiet())		# uc for M8ABC
        # Live: DMs and posts from M8ABC as T3EST watches, and T3EST's own with their receipts
        texts = ["Hello from M8ABC", "Café at 7? ☕ 73", "Line with \"quotes\" and a \\ backslash"]
        for i, txt in enumerate(texts):
            b.send({"t": "m", "fc": "M8ABC", "tc": "T3EST", "m": txt, "ts": now + i})
        for i in range(3):
            b.send({"t": "cp", "cid": 1, "fc": "M8ABC", "ts": (now + 10 + i) * 1000, "p": f"Live post {i} on packet-general"})
        save("live", a.quiet())
        a.send({"t": "m", "fc": "T3EST", "tc": "M8ABC", "m": "Reply from the radio", "ts": now + 20})
        a.send({"t": "cp", "cid": 1, "fc": "T3EST", "ts": (now + 21) * 1000, "p": "Post from the radio"})
        save("receipts", a.quiet())
        a.send({"t": "k"})
        save("keepalive", a.quiet())
        remember(a)			# what the radio would keep for its next connect
        a.close()
        b.quiet()

        # Away: a backlog past maxNewPostsToReturnPerChannelOnConnect (8) on cid 1, a few on cid 2, DMs
        for i in range(12):
            b.send({"t": "cp", "cid": 1, "fc": "M8ABC", "ts": (now + 100 + i) * 1000,
                    "p": f"Backlog post {i}: " + "the quick brown fox jumps over the lazy dog " * (1 + i % 3)})
        for i in range(3):
            b.send({"t": "cp", "cid": 2, "fc": "M8ABC", "ts": (now + 200 + i) * 1000, "p": f"Ham radio post {i}"})
        for i in range(6):
            b.send({"t": "m", "fc": "M8ABC", "tc": "T3EST", "ts": now + 300 + i,
                    "m": f"Away message {i} " + "x" * (40 * i)})
        b.quiet()

        a = Client("T3EST")
        a.lm, a.lhts, a.lp = a_state
        a.send(a.connect_obj())
        save("reconnect", a.quiet(3))
        a.send({"t": "cu", "cid": 1, "pc": 10})
        save("unpause", a.quiet())
        a.send({"t": "cs", "s": 1, "cid": 3, "lcp": 0})
        save("subscribe", a.quiet())
        a.send({"t": "cpb", "cid": 1, "pc": 4})
        save("post_batch", a.quiet())
        a.close()

        a = Client("T3EST")
        a.send(a.connect_obj(fresh=True))
        save("new_browser", a.quiet(3))
        a.close()
        b.close()
    finally:
        wps.kill()
        wps.wait(5)
        shutil.rmtree(work, ignore_errors=True)
    big = sorted(sizes, reverse=True)[:5]
    print("largest JSON frames: " + ", ".join(f"{j} B ({t} in {n}, {k} {w} B on the wire)" for j, w, k, t, n in big))
    print("largest on the wire: %d B" % max(w for _, w, _, _, _ in sizes))


a_state = None


def remember(cl):
    global a_state
    a_state = (cl.lm, cl.lhts, dict(cl.lp))


if __name__ == "__main__":
    main()
