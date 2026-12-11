#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Does WPS survive a compressed frame (whatspyc's 4-byte delimiter C3 83 C2 80) split across two reads, as two AX.25
I frames would split it at the node? Sends one whole, then the same frame split inside its closing delimiter, then
one split in its base64 only, each on a fresh connection, and says whether WPS answered (mr) or dropped the link.
  WPS_DIR=... python3 tests/wps_split.py"""
import base64, json, os, socket, sys, time, zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import wps_capture  # noqa: E402

D = b"\xc3\x83\xc2\x80"


def frame(obj):
    return D + base64.b64encode(zlib.compress(json.dumps(obj, separators=(",", ":")).encode(), 9)) + D + b"\r\n"


def attempt(call, pieces):
    s = socket.create_connection(("127.0.0.1", wps_capture.PORT))
    s.sendall((call + "\r\n").encode())
    time.sleep(0.5)
    s.sendall(json.dumps({"t": "c", "n": call, "c": call, "lm": 0, "le": 0, "led": 0, "lhts": 0, "lcts": 1,
                          "v": "0.1.0", "cc": []}).encode() + b"\r\n")
    time.sleep(1)
    s.settimeout(0.3)
    try:
        while s.recv(65536):
            pass
    except socket.timeout:
        pass
    for p in pieces:
        s.sendall(p)
        time.sleep(0.3)	# separate reads at WPS
    got = b""
    s.settimeout(2)
    try:
        while True:
            d = s.recv(65536)
            if not d:
                break
            got += d
    except socket.timeout:
        pass
    s.close()
    return b'"t":"mr"' in got, len(got)


def main():
    wps, work = wps_capture.start_wps()
    try:
        for name, call, how in (("whole", "T1EST", None), ("split in the delimiter", "T2EST", "delim"),
                                ("split in the base64", "T3EST", "b64")):
            f = frame({"t": "m", "fc": call, "tc": call, "ts": int(time.time()),
                       "m": "Long " + "the quick brown fox jumps over the lazy dog " * 9})
            cut = len(f) - 5 if how == "delim" else 40	# inside the closing delimiter (C3 | 83 C2 80), or in the base64
            pieces = [f] if how is None else [f[:cut], f[cut:]]
            ok, n = attempt(call, pieces)
            print(f"{name:24} {len(f)} B: {'answered' if ok else 'NO ANSWER (link dropped)'} ({n} B back)")
    finally:
        wps.kill()
        wps.wait(5)


if __name__ == "__main__":
    main()
