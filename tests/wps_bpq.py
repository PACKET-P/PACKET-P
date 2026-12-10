#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Interop: the WhatsPac client (src/pkt/pkt_wps.c on src/pkt/ax25_link.c, tests/wps_bpq.c as G0ABC-7) against a
real WPS behind LinBPQ (tests/bpq/wps/bpq32.cfg: node M0BPQ, application WPS) over KISS TCP (make -C tests interop-wps;
LinBPQ from ci/build-tools.sh, or LINBPQ=; WPS_DIR a WPS checkout, tested at 5fd2305). Exit status 0 when every check
passed.
  WPS_DIR=... python3 tests/wps_bpq.py tests/build/wps_bpq"""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import wps_capture  # noqa: E402  (its WPS start-up)

PROG = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "build", "wps_bpq")
BPQ = os.environ.get("LINBPQ", os.path.join(HERE, "..", "build", "ci-tools", "linbpq"))


def main():
    wps, wps_work = wps_capture.start_wps()
    work = tempfile.mkdtemp(prefix="bpqwps-")
    shutil.copy(os.path.join(HERE, "bpq", "wps", "bpq32.cfg"), work)
    prog = subprocess.Popen([PROG, "8100"], stdout=subprocess.PIPE, text=True)
    assert prog.stdout.readline().strip() == "LISTENING"
    bpq = subprocess.Popen([BPQ], cwd=work, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for line in prog.stdout:
            print(line, end="", flush=True)
        return prog.wait(timeout=10)
    finally:
        bpq.kill()
        bpq.wait(5)
        wps.kill()
        wps.wait(5)
        if os.environ.get("KEEP"):
            print("kept " + work + " " + wps_work)
        else:
            shutil.rmtree(work, ignore_errors=True)
            shutil.rmtree(wps_work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
