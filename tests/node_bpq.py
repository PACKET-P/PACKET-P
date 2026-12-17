#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Interop: the tiny NET/ROM node (tests/node_kiss, G0NOD-1 alias PKT) against LinBPQ (tests/bpq/bpq32-node.cfg, node
M0BPQ alias BPQ) over KISS TCP (make -C tests interop-node; LinBPQ from ci/build-tools.sh, or LINBPQ=):
  1. NODES both ways: we learn M0BPQ, BPQ learns PKT:G0NOD-1
  2. BPQ's console connects to us over AX.25 (C 1 G0NOD-1): banner, prompt, ? P N, B
  3. BPQ's console connects to us through NET/ROM (C PKT): an interlink and a circuit; our prompt, a command, B
  4. a user on our node connects onward to BPQ's node through NET/ROM (C BPQ at our prompt): BPQ's command answers
Exit status 0 when every check passed.
  python3 tests/node_bpq.py tests/build/node_kiss"""
import os, re, shutil, socket, subprocess, sys, tempfile, time

NODE = sys.argv[1] if len(sys.argv) > 1 else "tests/build/node_kiss"
HERE = os.path.dirname(os.path.abspath(__file__))
BPQ = os.environ.get("LINBPQ", os.path.join(HERE, "..", "build", "ci-tools", "linbpq"))
results = []


def check(ok, what, extra=""):
    results.append(ok)
    print(("ok   " if ok else "FAIL ") + what + ((" -- " + extra) if (extra and not ok) else ""), flush=True)


class Node:
    def __init__(self):
        self.p = subprocess.Popen([NODE, "8101", "G0NOD-1", "PKT", "20"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, bufsize=1)
        os.set_blocking(self.p.stdout.fileno(), False)
        self.lines = []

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

    def dump(self):
        self.lines.clear()
        self.p.stdin.write("dump\n")
        self.p.stdin.flush()
        time.sleep(0.5)
        self.read()
        return "\n".join(self.lines)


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
        self.all = ""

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
                    t = d.decode("latin-1").replace("\x00", "")
                    self.buf += t
                    self.all += t
            except socket.timeout:
                pass
        return False


def main():
    work = tempfile.mkdtemp(prefix="bpq-")
    shutil.copy(os.path.join(HERE, "bpq", "bpq32-node.cfg"), os.path.join(work, "bpq32.cfg"))
    node = Node()
    check(node.expect("LISTENING", 5) is not None, "node_kiss listening")
    bpq = subprocess.Popen([BPQ], cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        check(node.expect("KISS CLIENT", 30) is not None, "LinBPQ's KISS TCP port connected")
        tn = Telnet()
        check(tn.expect("user:", 10), "BPQ telnet login prompt")
        tn.send("test")
        tn.expect("password:", 5)
        tn.send("test")
        check(tn.expect(r"BPQ\}|Connected to|M0BPQ", 10), "BPQ telnet logged in")

        # 1: NODES both ways (BPQ broadcasts every minute, we every 20 s)
        t_end = time.time() + 150
        learned = False
        while time.time() < t_end and not learned:
            d = node.dump()
            learned = "M0BPQ" in d
            if not learned:
                time.sleep(5)
        check(learned, "we learned M0BPQ from BPQ's NODES broadcast", node.dump())
        tn.send("NODES")
        check(tn.expect(r"PKT:G0NOD-1", 20), "BPQ learned PKT:G0NOD-1 from ours", tn.buf[-300:])

        # 2: BPQ's console to us over AX.25
        tn.send("C 1 G0NOD-1")
        check(tn.expect(r"Welcome to the DM-32 node", 30), "AX.25 connect: our banner", tn.buf[-300:])
        check(tn.expect(r"PKT:G0NOD-1\}", 10), "AX.25 connect: our prompt", tn.buf[-300:])
        tn.send("?")
        check(tn.expect(r"\? N P C B", 15), "? answers the four commands", tn.buf[-300:])
        tn.send("P")
        check(tn.expect(r"1 Radio", 15), "P lists the port", tn.buf[-300:])
        tn.send("N")
        check(tn.expect(r"BPQ:M0BPQ", 15), "N lists BPQ's node", tn.buf[-300:])
        tn.send("B")
        check(tn.expect(r"73", 15), "B says 73", tn.buf[-300:])
        check(tn.expect(r"(?i)disconnected|returned to node|BPQ\}", 30), "and the link is released", tn.buf[-300:])

        # 3: BPQ's console to us over NET/ROM
        time.sleep(2)
        tn.send("C PKT")
        ok = tn.expect(r"Welcome to the DM-32 node", 60)
        check(ok, "NET/ROM connect (C PKT): our banner", tn.buf[-300:])
        check(tn.expect(r"PKT:G0NOD-1\}", 10), "NET/ROM connect: our prompt", tn.buf[-300:])
        tn.send("P")
        check(tn.expect(r"1 Radio", 20), "a command over the circuit", tn.buf[-300:])

        # 4: from our prompt on to BPQ's node, through NET/ROM
        tn.send("C BPQ")
        check(tn.expect(r"Trying BPQ", 15), "C BPQ: trying", tn.buf[-300:])
        check(tn.expect(r"\*\*\* Connected to BPQ", 60), "C BPQ: connected through NET/ROM", tn.buf[-400:] + node.dump())
        tn.send("?")
        check(tn.expect(r"(?i)CONNECT|NODES|BYE", 30), "BPQ's own node answers a command at the far end", tn.buf[-300:])
        tn.send("B")
        tn.expect(r"(?i)disconnected|returned to node|73", 30)
        # whatever is left, hang up
        tn.send("B")
        time.sleep(3)
    finally:
        bpq.terminate()
        try:
            node.p.stdin.write("quit\n")
            node.p.stdin.flush()
        except OSError:
            pass
        node.p.terminate()
    print("%d/%d checks passed" % (sum(results), len(results)))
    return 0 if all(results) else 1


sys.exit(main())
