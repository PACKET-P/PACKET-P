#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Interop: the mail client (src/pkt/pkt_mail.c on src/pkt/ax25_link.c, tests/mail_bpq.c as G0ABC-7) against LinBPQ's
BBS (tests/bpq/mail/bpq32.cfg: node M0BPQ, BBS M0BPQ-1) over KISS TCP (make -C tests interop-mail; LinBPQ from ci/build-tools.sh, or LINBPQ=). Exit status 0 when every check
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
    prog = subprocess.Popen([PROG, "8100"], stdout=subprocess.PIPE, text=True)
    assert prog.stdout.readline().strip() == "LISTENING"
    bpq = subprocess.Popen([BPQ, "mail"], cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for line in prog.stdout:
            print(line, end="", flush=True)
        return prog.wait(timeout=10)
    finally:
        bpq.kill()
        bpq.wait(5)
        if os.environ.get("KEEP"):
            print("kept " + work)
        else:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
