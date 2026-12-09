#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Two-radio packet test against dm32dual: configure both radios over the debug link, set the packet modem with KISS
SETHW, send one AX.25 UI frame into radio A's KISS port and wait for it on radio B's.

    pkt_e2e.py [--a PORT] [--b PORT] [--tools DIR] [--wait S] MODE [MODE...]

MODE: 6 AFSK 1200, 7 AFSK 1200 IL2P, 5 QPSK 3600, 4 GFSK 4800, 3 C4FSK 9600.
"""
import argparse
import os
import socket
import sys
import time

FEND, FESC, TFEND, TFESC = 0xC0, 0xDB, 0xDC, 0xDD
MODES = {6: "AFSK1200", 7: "AFSK1200-IL2P", 5: "QPSK3600", 4: "GFSK4800", 3: "C4FSK9600"}
CALL_A, CALL_B = "M0AAA", "M0BBB"


def ax25_addr(call, ssid, last):
    c = call.ljust(6)[:6].encode()
    return bytes(b << 1 for b in c) + bytes([0x60 | (ssid << 1) | (1 if last else 0)])


def ui_frame(text):
    return ax25_addr("APRS", 0, False) + ax25_addr(CALL_A, 1, True) + b"\x03\xf0" + text.encode()


def kiss(cmd, payload):
    out = bytearray([FEND, cmd])
    for b in payload:
        out += bytes([FESC, TFEND]) if b == FEND else bytes([FESC, TFESC]) if b == FESC else bytes([b])
    out.append(FEND)
    return bytes(out)


def kiss_frames(buf):
    """(cmd, payload) of each complete KISS frame in buf."""
    out, cur, inside, esc = [], bytearray(), False, False
    for b in buf:
        if b == FEND:
            if inside and cur:
                out.append((cur[0], bytes(cur[1:])))
            cur, inside, esc = bytearray(), True, False
        elif inside:
            if esc:
                cur.append(FEND if b == TFEND else FESC if b == TFESC else b)
                esc = False
            elif b == FESC:
                esc = True
            else:
                cur.append(b)
    return out


def link(tools, port):
    sys.path.insert(0, tools)
    import rfoundry_debug as r
    return r, r.DebugLink(f"socket://127.0.0.1:{port}", timeout=5.0)


def counters(tools, port, keys=("aprs.",)):
    r, dl = link(tools, port)
    try:
        _, _, kv = dl.view_section("aprs")
        return {k: v for k, v in kv.items() if k.startswith(keys)}
    finally:
        dl.close()


def configure(tools, port, call):
    r, dl = link(tools, port)
    try:
        dl.aprs_test_call(call)
        dl.aprs_set("kiss", 1)
        dl.aprs_set("rx", 1)
        dl.aprs_set("region", 6)        # custom: freq_hz is the APRS frequency
        dl.aprs_set("freq_hz", 145500000)   # the builtin codeplug's channel 1 (Simplex 145.500, FM)
        time.sleep(0.5)
    finally:
        dl.close()


def raw(port):
    s = socket.create_connection(("127.0.0.1", port))
    s.settimeout(0.2)
    return s


def drain(s, t):
    end, got = time.time() + t, b""
    while time.time() < end:
        try:
            d = s.recv(4096)
            if not d:
                break
            got += d
        except socket.timeout:
            pass
    return got


def run_mode(a, mode, tools, wait):
    print(f"=== mode {mode} {MODES.get(mode, '?')} ===", flush=True)
    for port in (a.a, a.b):
        s = raw(port)
        s.sendall(kiss(0x06, bytes([mode])))
        echo = drain(s, 2.0)
        s.close()
        print(f"  port {port} SETHW {mode}: echo {echo.hex(' ') or '(none)'}")
    before = counters(tools, a.b)
    text = f"pkt test mode {mode} {int(time.time()) % 100000}"
    frame = ui_frame(text)
    sb = raw(a.b)
    drain(sb, 0.5)
    sa = raw(a.a)
    sa.sendall(kiss(0x00, frame))
    t0 = time.time()
    got_b = b""
    ok = False
    while time.time() - t0 < wait:
        got_b += drain(sb, 1.0)
        if any(c == 0x00 and p == frame for c, p in kiss_frames(got_b)):
            ok = True
            break
    drain(sa, 0.2)
    sa.close()
    sb.close()
    dt = time.time() - t0
    frames_b = kiss_frames(got_b)
    print(f"  sent {len(frame)} B: {frame.hex()}")
    print(f"  B KISS frames: {[(c, p.hex()) for c, p in frames_b]}")
    print(f"  RESULT mode {mode}: {'RECEIVED' if ok else 'NOT received'} after {dt:.1f} s wall")
    ca = counters(tools, a.a)
    cb = counters(tools, a.b)
    keys_a = ("aprs.rf_sent", "aprs.rf_failed", "aprs.rf_fail", "aprs.rf_busy", "aprs.host_in", "aprs.host_dropped",
              "aprs.txq_dropped", "aprs.block", "aprs.call", "aprs.modem")
    print("  A:", " ".join(f"{k}={ca.get(k)}" for k in keys_a if k in ca))
    print("  B:", " ".join(f"{k}={cb.get(k)}({before.get(k)})" for k in sorted(cb)
                          if k.startswith(("aprs.rx", "aprs.host_out", "aprs.stations", "aprs.modem"))))
    return ok


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--a", type=int, default=5601)
    p.add_argument("--b", type=int, default=5602)
    p.add_argument("--tools", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "rf", "tools"))
    p.add_argument("--wait", type=float, default=60.0)
    p.add_argument("--no-config", action="store_true")
    p.add_argument("modes", type=int, nargs="+")
    a = p.parse_args()
    if not a.no_config:
        configure(a.tools, a.a, CALL_A)
        configure(a.tools, a.b, CALL_B)
    results = {m: run_mode(a, m, a.tools, a.wait) for m in a.modes}
    print("SUMMARY", " ".join(f"{m}:{'ok' if v else 'FAIL'}" for m, v in results.items()))
    return 0 if all(results.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
