#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""WhatsPac end to end on the firmware (CONFIG_PKT_WPS, patch 0105): two emulated DM-32UVs in dm32dual, LinBPQ and a
real WPS behind it. Radio B is LinBPQ's KISS TNC (emu/bpq_demo_setup.py), the node M0BPQ runs WPS as the application
WPS (tests/bpq/wps/bpq32.cfg, with the emulator's settings from emu/bpq_demo.sh). Over its debug link radio A
(M0AAA): the clock set, a session opened through the node, caught up, a DM to itself and a post to channel 1 sent and
acknowledged, the session closed. tools/extended.sh wps-e2e; exit status 0 when every check passes.
  emu/wps_e2e.py [--emu build/ci-tools/dm32dual] [--fw build/rf/build/dm32/rfoundry_dm32] [--tools build/rf/tools]
                 [--linbpq build/ci-tools/linbpq] (WPS from ref/wps, or WPS_DIR=)"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(TOP, "tests"))
import wps_capture  # noqa: E402  (its WPS start-up, port 63101)

PORT_A, PORT_B, BPQ_TELNET = 5611, 5612, 8124
checks = fails = 0


def check(ok, what):
    global checks, fails
    checks += 1
    if not ok:
        fails += 1
    print(("PASS " if ok else "FAIL ") + what, flush=True)
    return ok


def kv(text):
    out = {}
    for line in text.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            out[k] = v
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--emu", default=os.path.join(TOP, "build", "ci-tools", "dm32dual"))
    ap.add_argument("--fw", default=os.path.join(TOP, "build", "rf", "build", "dm32", "rfoundry_dm32"))
    ap.add_argument("--tools", default=os.path.join(TOP, "build", "rf", "tools"))
    ap.add_argument("--linbpq", default=os.path.join(TOP, "build", "ci-tools", "linbpq"))
    a = ap.parse_args()
    sys.path.insert(0, a.tools)
    import rfoundry_debug as R

    work = tempfile.mkdtemp(prefix="wpse2e-")
    procs, work_dirs = [], []
    try:
        wps, wps_work = wps_capture.start_wps()
        procs.append(wps)
        work_dirs = [wps_work]
        emu = subprocess.Popen([a.emu, a.fw + ".bin", "--symbols", a.fw + ".elf", "--tcp-a", str(PORT_A), "--tcp-b",
                                str(PORT_B), "--no-idle-skip"], stdout=open(os.path.join(work, "dm32dual.log"), "w"),
                               stderr=subprocess.STDOUT)
        procs.append(emu)
        time.sleep(30)	# boot
        subprocess.run([sys.executable, os.path.join(HERE, "bpq_demo_setup.py"), "--a", str(PORT_A), "--b",
                        str(PORT_B), "--tools", a.tools, "--mode", "6"], check=True)
        # The emulator's settings (emu/bpq_demo.sh): no KISS parameters (SLOTTIME's 0x03 would open B's terminal),
        # LinBPQ's timers for radios running at about 0.3x the wall clock
        cfg = open(os.path.join(TOP, "tests", "bpq", "wps", "bpq32.cfg")).read()
        cfg = cfg.replace(" PROTOCOL=KISS\n", " PROTOCOL=KISS\n KISSOPTIONS=NOPARAMS\n")
        cfg = cfg.replace(" FRACK=4000\n", " FRACK=20000\n").replace(" RETRIES=8\n", " RETRIES=10\n")
        cfg = cfg.replace("TCPPORT=8100", "TCPPORT=%d" % PORT_B).replace("TCPPORT=8123", "TCPPORT=%d" % BPQ_TELNET)
        open(os.path.join(work, "bpq32.cfg"), "w").write(cfg)
        bpq = subprocess.Popen([a.linbpq], cwd=work, stdout=open(os.path.join(work, "linbpq.log"), "w"),
                               stderr=subprocess.STDOUT)
        procs.append(bpq)
        time.sleep(5)

        dl = R.DebugLink("socket://127.0.0.1:%d" % PORT_A, timeout=5)
        dl.request(R.CLOCK, bytes([R.CLOCK_OP_SET]) + struct.pack("<I", int(time.time())))
        get = lambda: kv(dl.request(R.WPS, bytes([R.WPS_OP_GET]))[1].decode("utf-8", "replace"))
        check(get().get("wps.state") == "idle", "no session at start")
        dl.request(R.WPS, bytes([R.WPS_OP_OPEN]) + b"M0BPQ|WPS|Emulator")
        st, end = {}, time.time() + 300
        while time.time() < end:
            st = get()
            if st.get("wps.state") in ("live", "failed"):
                break
            time.sleep(2)
        check(st.get("wps.state") == "live", "caught up through the node (state %s, %s)" %
              (st.get("wps.state"), st.get("wps.status")))
        check(int(st.get("wps.dir", "0")) >= 1, "the channel list (%s channels)" % st.get("wps.dir"))
        check(int(st.get("wps.bad", "1")) == 0, "no bad frames")

        # A DM to ourselves (WPS sends it back), a post to channel 1 once subscribed
        dl.request(R.WPS, bytes([R.WPS_OP_SEND]) + b"M0AAA\tHello from the emulated radio")
        dl.request(R.WPS, bytes([R.WPS_OP_SUBSCRIBE]) + struct.pack("<HB", 1, 1))
        end = time.time() + 120	# the subscription's answer over AX.25 in the emulator's slower time
        while time.time() < end and not any(" #1 " in v for k, v in get().items() if k.startswith("wps.chat.")):
            time.sleep(2)
        time.sleep(2)	# one request at a time: the subscribe has been taken
        dl.request(R.WPS, bytes([R.WPS_OP_SEND]) + b"#1\tA post from the emulator")
        dm_ok = post_ok = False
        end = time.time() + 180
        while time.time() < end and not (dm_ok and post_ok):
            st = get()
            for i in range(int(st.get("wps.chats", "0"))):
                v = st.get("wps.chat.%d" % i, "").split(" ")
                if len(v) < 2:
                    continue
                hist = dl.request(R.WPS, bytes([R.WPS_OP_HISTORY, int(v[0])]))[1].decode("utf-8", "replace")
                for line in hist.splitlines():
                    f = line.split(" ", 3)
                    acked = len(f) > 1 and int(f[1]) & 2
                    if "Hello from the emulated radio" in line and acked:
                        dm_ok = True
                    if "A post from the emulator" in line and acked:
                        post_ok = True
            time.sleep(3)
        check(dm_ok, "the DM to ourselves acknowledged")
        check(post_ok, "the post to channel 1 acknowledged")
        dl.request(R.WPS, bytes([R.WPS_OP_CLOSE]))
        end = time.time() + 120
        while time.time() < end and get().get("wps.state") not in ("idle", "failed"):
            time.sleep(2)
        st = get()
        check(st.get("wps.state") in ("idle", "failed"), "closed (state %s)" % st.get("wps.state"))
        dl.close()
    finally:
        for p in procs:
            p.kill()
            p.wait(5)
        if os.environ.get("KEEP"):
            print("kept " + work)
        else:
            for d in [work] + work_dirs:
                shutil.rmtree(d, ignore_errors=True)
    print("%s: %d checks, %d failed" % ("PASS" if fails == 0 else "FAIL", checks, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
