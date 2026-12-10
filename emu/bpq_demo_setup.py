#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Set up dm32dual's two radios for a LinBPQ demo (emu/bpq_demo.sh): A is the station on camera (call M0AAA, its
channel in PACKET mode), B is LinBPQ's KISS TNC (the node's callsign, its channel in PACKET mode, KISS on, the
modem set by KISS SETHW). After this B's UART carries KISS only: LinBPQ connects to it.
  bpq_demo_setup.py --a 5601 --b 5602 --tools build/rf/tools [--mode 6]"""
import argparse
import socket
import sys
import time


def drain(s, t):
    got, end = b"", time.time() + t
    while time.time() < end:
        try:
            d = s.recv(4096)
            if not d:
                break
            got += d
        except socket.timeout:
            pass
    return got


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--a", type=int, required=True)
    ap.add_argument("--b", type=int, required=True)
    ap.add_argument("--tools", required=True, help="RadioFoundry's tools (rfoundry_debug.py)")
    ap.add_argument("--mode", type=int, default=6, help="the packet mode, as KISS SETHW (6 AFSK 1200)")
    ap.add_argument("--call-a", default="M0AAA")
    ap.add_argument("--node", default="M0BPQ", help="LinBPQ's NODECALL: radio B's callsign")
    a = ap.parse_args()
    sys.path.insert(0, a.tools)
    import rfoundry_debug as R
    dl = R.DebugLink("socket://127.0.0.1:%d" % a.a, timeout=3)
    dl.aprs_test_call(a.call_a)
    dl.dmr_fields(mode="packet", cc=a.mode)     # a temporary change: Back at Home drops it
    dl.close()
    dl = R.DebugLink("socket://127.0.0.1:%d" % a.b, timeout=3)
    # LinBPQ's TNC: the frames it sends go out only with the radio's own callsign as their source (station
    # identification), and connected-mode ones only from a PACKET channel
    dl.aprs_test_call(a.node)
    dl.dmr_fields(mode="packet", cc=a.mode)
    dl.aprs_set("kiss", 1)
    dl.close()
    time.sleep(0.5)
    s = socket.create_connection(("127.0.0.1", a.b))
    s.settimeout(0.5)
    # The serial terminal can end up holding B's port after the debug link (seen in dm32dual: a cmd: prompt, KISS
    # output held, so LinBPQ hears nothing): leave it for KISS
    s.sendall(b"\r")
    if b"cmd:" in drain(s, 3):
        s.sendall(b"KISS ON\r")
        drain(s, 2)
        print("B's serial terminal had the port: KISS ON")
    s.sendall(bytes([0xC0, 0x06, a.mode, 0xC0]))    # KISS SETHW: the modem
    drain(s, 1)
    s.close()
    print("set up: A %s on a PACKET channel (mode %d), B a KISS TNC" % (a.call_a, a.mode))


if __name__ == "__main__":
    main()
