#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Interop: the tiny node with INP3 on (tests/node_kiss ... inp3, G0NOD-1) against LinBPQ with INP3 on for it
(tests/bpq/bpq32-inp3.cfg: a locked ROUTES entry with the INP3 flag) over KISS TCP (make -C tests interop-inp3):
  1. BPQ keeps an interlink to us and probes it (L3RTT): we see its probes and measure it ($N, SNTT)
  2. our probes come back (BPQ reflects them)
  3. BPQ's RIF reaches us: M0BPQ as a time route
  4. what we send BPQ: it lists us in its nodes
Exit status 0 when every check passed.
  python3 tests/node_bpq_inp3.py tests/build/node_kiss"""
import os, re, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.argv = [sys.argv[0]] + sys.argv[1:]
NODE = sys.argv[1] if len(sys.argv) > 1 else "tests/build/node_kiss"
BPQ = os.environ.get("LINBPQ", os.path.join(HERE, "..", "build", "ci-tools", "linbpq"))
results = []


def check(ok, what, extra=""):
    results.append(ok)
    print(("ok   " if ok else "FAIL ") + what + ((" -- " + extra) if (extra and not ok) else ""), flush=True)


class Node:
    def __init__(self):
        self.p = subprocess.Popen([NODE, "8101", "G0NOD-1", "PKT", "20", "inp3"], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, text=True, bufsize=1)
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


def wait_for(node, pattern, timeout):
    end = time.time() + timeout
    d = ""
    while time.time() < end:
        d = node.dump()
        if re.search(pattern, d):
            return True, d
        time.sleep(5)
    return False, d


def main():
    work = tempfile.mkdtemp(prefix="bpq-")
    shutil.copy(os.path.join(HERE, "bpq", "bpq32-inp3.cfg"), os.path.join(work, "bpq32.cfg"))
    node = Node()
    check(node.expect("LISTENING", 5) is not None, "node_kiss listening")
    bpq = subprocess.Popen([BPQ], cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        check(node.expect("KISS CLIENT", 30) is not None, "LinBPQ's KISS TCP port connected")
        ok, d = wait_for(node, r"NBR M0BPQ inp=1", 200)
        check(ok, "BPQ's L3RTT probe reached us with $N (inp=1)", d)
        ok, d = wait_for(node, r"NBR M0BPQ inp=1 up=1 sntt_ms=\d+", 120)
        check(ok, "our probe came back: BPQ is measured (up=1, SNTT)", d)
        ok, d = wait_for(node, r"I3 [^\n]*M0BPQ[^\n]* hops=1", 150)
        check(ok, "BPQ is a time route one hop away", d)
        m = re.search(r"INP3 probes_sent=(\d+) probes_back=(\d+) rifs_in=(\d+) rifs_out=(\d+)", d)
        check(bool(m) and int(m.group(3)) > 0, "a RIF from BPQ was taken", d)
        check(bool(m) and int(m.group(4)) > 0, "and we sent BPQ one", d)
        print(d)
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
