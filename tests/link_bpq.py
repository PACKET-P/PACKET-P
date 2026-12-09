#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Interop: src/pkt/ax25_link (tests/link_kiss_peer, as G0ABC-7) against LinBPQ (tests/bpq/bpq32.cfg, node M0BPQ) over
KISS TCP (make -C tests interop-bpq; LinBPQ from ci/build-tools.sh, or LINBPQ=):
  1. we connect to the node, get its CTEXT, run a command (INFO), and BYE: the node disconnects us
  2. a longer exchange: NODES and ? (several I frames each way)
  3. BPQ (its telnet console) connects to us; text each way; we disconnect
Exit status 0 when every check passed.
  python3 tests/link_bpq.py tests/build/link_kiss_peer"""
import os, re, shutil, socket, subprocess, sys, tempfile, time

PEER = sys.argv[1] if len(sys.argv) > 1 else "tests/build/link_kiss_peer"
BPQ = os.environ.get("LINBPQ", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "ci-tools", "linbpq"))
HERE = os.path.dirname(os.path.abspath(__file__))
results = []


def check(ok, what):
    results.append(ok)
    print(("ok   " if ok else "FAIL ") + what, flush=True)


class Peer:
    def __init__(self):
        self.p = subprocess.Popen([PEER, "8100", "G0ABC-7"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                                  bufsize=1)
        os.set_blocking(self.p.stdout.fileno(), False)
        self.lines = []

    def cmd(self, s):
        self.p.stdin.write(s + "\n")
        self.p.stdin.flush()

    def read(self):
        try:
            for line in self.p.stdout:
                self.lines.append(line.rstrip("\n"))
        except (BlockingIOError, TypeError):
            pass

    def expect(self, pattern, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            self.read()
            for i, line in enumerate(self.lines):
                if re.search(pattern, line):
                    del self.lines[:i + 1]
                    return line
            time.sleep(0.05)
        return None

    def text(self, timeout):
        """Everything received in timeout seconds, the RX lines joined"""
        end = time.time() + timeout
        out = ""
        while time.time() < end:
            self.read()
            while self.lines:
                line = self.lines.pop(0)
                if line.startswith("RX "):
                    out += line[3:]
            time.sleep(0.05)
        return out


class Telnet:
    def __init__(self, port=8010):
        for _ in range(100):
            try:
                self.s = socket.create_connection(("127.0.0.1", port))
                break
            except OSError:
                time.sleep(0.2)
        self.s.settimeout(0.2)
        self.buf = ""

    def send(self, line):
        self.s.sendall(line.encode() + b"\r\n")

    def expect(self, pattern, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            m = re.search(pattern, self.buf, re.S)
            if m:
                self.buf = self.buf[m.end():]
                return True
            try:
                d = self.s.recv(4096)
                if d:
                    self.buf += d.decode("latin-1")
            except socket.timeout:
                pass
        return False


def main():
    work = tempfile.mkdtemp(prefix="bpq-")
    shutil.copy(os.path.join(HERE, "bpq", "bpq32.cfg"), work)
    peer = Peer()
    check(peer.expect("LISTENING", 5) is not None, "link_kiss_peer listening")
    bpq = subprocess.Popen([BPQ], cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        check(peer.expect("KISS CLIENT", 30) is not None, "LinBPQ's KISS TCP port connected")
        time.sleep(2)
        # 1
        peer.cmd("connect M0BPQ")
        check(peer.expect("EV CONNECTED", 20) is not None, "we connect to M0BPQ")
        t = peer.text(4)
        check("Welcome to the M0BPQ test node" in t, f"its CTEXT ({t[:60]!r})")
        peer.cmd("send INFO")
        t = peer.text(5)
        check(len(t) > 0, f"INFO answered ({t[:60]!r})")
        # 2
        peer.cmd("send ?")
        t = peer.text(6)
        check("NODES" in t.upper() or "CONNECT" in t.upper(), f"? lists the commands ({len(t)} bytes)")
        peer.cmd("send BYE")
        check(peer.expect("EV DISCONNECTED", 20) is not None, "BYE: the node disconnects us")
        # 3
        peer.cmd("accept 1")
        tn = Telnet()
        check(tn.expect("user:", 10), "BPQ telnet login prompt")
        tn.send("test")
        tn.expect("password:", 5)
        tn.send("test")
        check(tn.expect(r"BPQ\}|Connected to|M0BPQ", 10), "BPQ telnet logged in")
        tn.send("C 1 G0ABC-7")
        check(peer.expect("EV CONNECTED", 30) is not None, "BPQ connects to us (incoming)")
        check(tn.expect(r"Connected to G0ABC-7", 20), "BPQ says it is connected")
        peer.cmd("send hello from the DM-32 link layer")
        check(tn.expect("hello from the DM-32 link layer", 20), "our text reaches BPQ's console")
        tn.send("and back from BPQ")
        t = peer.text(6)
        check("and back from BPQ" in t, f"BPQ's text reaches us ({t[:60]!r})")
        peer.cmd("disc")
        check(peer.expect("EV DISCONNECTED", 20) is not None, "we disconnect")
        check(tn.expect(r"(?i)disconnected|returned to node", 20), "BPQ sees the disconnect")
    finally:
        bpq.terminate()
        peer.cmd("quit")
        time.sleep(0.5)
        shutil.rmtree(work, ignore_errors=True)
    print(f"{'PASS' if all(results) else 'FAIL'}: {sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
