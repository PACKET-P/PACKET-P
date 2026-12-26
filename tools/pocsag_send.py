#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""One POCSAG page from a radio with a test build (CONFIG_POCSAG_TX=y), for testing the pager's receiver on a second
radio. The images we release can't do this. Listens first, then keys at the APRS power setting: set it low.

    tools/pocsag_send.py --port /dev/ttyUSB1 --freq 438.8 --ric 88 "Test page"
    tools/pocsag_send.py --port /dev/ttyUSB1 --freq 438.8 --rubric 28 "WX-DL"            (its name)
    tools/pocsag_send.py --port /dev/ttyUSB1 --freq 438.8 --rubric 28 --item 3 "Rain"    (its news)
"""
import argparse
import os
import struct
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "rf", "tools"))
OP_PAGE_TEST = 64
KINDS = {"text": 0, "numeric": 1, "tone": 2}


def rubric(num, text, item=None):
    """(ric, text) of a DAPNET rubric's name, or of its news with an item: every character one up."""
    body = "".join(chr(ord(c) + 1) for c in text)
    if item is None:
        return 4512, "1" + chr(num + 0x1F) + "*" + body
    return 4520, chr(num + 0x1F) + chr(item + 0x20) + body


def send(link, hz, ric, text, func=None, kind="text", baud=1200, repeat=1):
    """Asks for the page and waits until it went out: True, or the reason's number (aprs_rf_result_t)."""
    k = KINDS[kind]
    func = (3 if kind == "text" else 0) if func is None else func
    before = link.view()["pager.test_sent"]
    body = struct.pack("<IIBBHB", hz, ric, func, k, baud, repeat) + text.encode("ascii")
    for left in range(20, -1, -1):
        try:
            link.aprs_request(OP_PAGE_TEST, body)
            break
        except Exception as e:      # the last page is still going out
            if "busy" not in str(e) or left == 0:
                raise
            time.sleep(0.5)
    end = time.time() + 20
    while time.time() < end:
        v = link.view()
        if v["pager.test_sent"] != before:
            return True
        if v["pager.test_last"] not in ("0", "255"):
            return int(v["pager.test_last"])
        time.sleep(0.2)
    return None


def main():
    import rfoundry_debug as rf
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", required=True)
    p.add_argument("--freq", type=float, required=True, help="MHz")
    p.add_argument("--ric", type=int)
    p.add_argument("--rubric", type=int, help="a rubric's name, or with --item its news, in place of --ric")
    p.add_argument("--item", type=int)
    p.add_argument("--func", type=int, choices=range(4))
    p.add_argument("--kind", choices=KINDS, default="text")
    p.add_argument("--baud", type=int, choices=(512, 1200, 2400), default=1200)
    p.add_argument("--repeat", type=int, default=1, help="the text this many times over, for a long page")
    p.add_argument("text", nargs="?", default="")
    a = p.parse_args()
    if (a.ric is None) == (a.rubric is None):
        p.error("give --ric or --rubric")
    if a.rubric is not None:
        a.ric, a.text = rubric(a.rubric, a.text, a.item)
    r = send(rf.DebugLink(a.port), round(a.freq * 1e6), a.ric, a.text, a.func, a.kind, a.baud, a.repeat)
    print("sent" if r is True else "not sent: %s" % r)
    return r is not True


if __name__ == "__main__":
    sys.exit(main())
