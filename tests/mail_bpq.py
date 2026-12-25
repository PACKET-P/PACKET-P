#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Interop: the mail client (src/pkt/pkt_mail.c on src/pkt/ax25_link.c, tests/mail_bpq.c as G0ABC-7) against LinBPQ's
BBS (tests/bpq/mail/bpq32.cfg: node M0BPQ, BBS M0BPQ-1), and through that node to the BBS of another
(far.cfg: node G0FAR, BBS G0FAR-1, over AXUDP), over KISS TCP (make -C tests interop-mail; LinBPQ from ci/build-tools.sh, or LINBPQ=). Exit status 0 when every check
passed.
  python3 tests/mail_bpq.py tests/build/mail_bpq"""
import os, shutil, subprocess, sys, tempfile

PROG = sys.argv[1] if len(sys.argv) > 1 else "tests/build/mail_bpq"
BPQ = os.environ.get("LINBPQ", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "ci-tools", "linbpq"))
HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    work = tempfile.mkdtemp(prefix="bpqmail-")
    for f in ("bpq32.cfg", "linmail.cfg"):
        shutil.copy(os.path.join(HERE, "bpq", "mail", f), work)
    # The node beyond it, G0FAR, with a BBS of its own, linked to it over AXUDP
    far = os.path.join(work, "far")
    os.mkdir(far)
    shutil.copy(os.path.join(HERE, "bpq", "mail", "far.cfg"), os.path.join(far, "bpq32.cfg"))
    with open(os.path.join(HERE, "bpq", "mail", "linmail.cfg")) as i, open(os.path.join(far, "linmail.cfg"), "w") as o:
        o.write(i.read().replace("M0BPQ", "G0FAR"))
    prog = subprocess.Popen([PROG, "8100"], stdout=subprocess.PIPE, text=True)
    assert prog.stdout.readline().strip() == "LISTENING"
    nodes = [subprocess.Popen([BPQ, "mail"], cwd=d, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
             for d in (work, far)]
    try:
        for line in prog.stdout:
            print(line, end="", flush=True)
        return prog.wait(timeout=10)
    finally:
        for n in nodes:
            n.kill()
            n.wait(5)
        if os.environ.get("KEEP"):
            print("kept " + work)
        else:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
