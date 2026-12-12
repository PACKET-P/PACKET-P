#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Key the DM-32 in each packet mode (short and long UI frames through KISS) while an RTL-SDR records.

  tools/txspectrum/capture.py --sdr-freq HZ --gain DB --out PREFIX [--tx-freq HZ] [--aprs-power N]
                              [--modes 3,0,1,2,6] [--short 2] [--long 2] [--quiet 3] [--radio /dev/ttyUSB0]

The radio on a PACKET channel (the VFO) on 438.800 MHz, or 145.200 with --tx-freq, into a dummy load; refused on any
other frequency. Each frame is a UI frame through KISS from the radio's own callsign (the radio sends no other source
on a PACKET channel), in mode m by KISS SETHW 16+m.

Packet keys at the APRS power setting (--aprs-power N: the board's level N-1; 1 = 500 mW, 4 = 5 W, 5 = 8 W on the
DM-32), not the radio's power level. After each burst the radio idles GAP times the burst's length: a duty cycle under
30 %.

Writes PREFIX.u8 (rtl_sdr IQ, 1.024 MS/s; tune 250 kHz above the carrier or its multiple: the analysis expects the
signal there) and PREFIX.json: the sample clock (host time against bytes read), a quiet stretch (the noise floor) and
per frame the mode, kind and the key-up time (last_tx_ms moves at key-up; tx_elapsed_ms stays 0 for packet). Puts back
the APRS power, the KISS setting and the channel's own mode (SETHW to it: clear_temporary doesn't end an override),
and checks them."""
import argparse
import json
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "build/rf/tools"))
import rfoundry_debug as R  # noqa: E402

FS = 1024000
FREQ = 438800000
FREQS = (438800000, 145200000)	# the frequencies the user has allowed for these tests (into a dummy load)
# keyed length per (mode, kind) in s, measured (500 mW run): sets the gap for the duty cycle
LEN = {(0, "short"): 0.15, (0, "long"): 0.25, (1, "short"): 0.15, (1, "long"): 0.20, (2, "short"): 0.17,
       (2, "long"): 0.27, (3, "short"): 0.17, (3, "long"): 0.27, (4, "short"): 0.22, (4, "long"): 0.42,
       (5, "short"): 0.25, (5, "long"): 0.51, (6, "short"): 0.33, (6, "long"): 1.13, (7, "short"): 0.45,
       (7, "long"): 1.25}
GAP = 2.5	# idle after each burst, times its length: duty cycle 1 / 3.5 = 29 %


def addr(call, last=False, cmd=False):
    c, _, s = call.partition("-")
    b = bytes((ord(x) << 1) for x in c.upper().ljust(6))
    return b + bytes([0x60 | (int(s or 0) << 1) | (0x80 if cmd else 0) | (1 if last else 0)])


def ui_frame(src, dst, info):
    return addr(dst, cmd=True) + addr(src, last=True) + bytes([0x03, 0xF0]) + info


def kiss(cmd, payload):
    out = bytearray([0xC0, cmd])
    for b in payload:
        out += {0xC0: b"\xDB\xDC", 0xDB: b"\xDB\xDD"}.get(b, bytes([b]))
    out.append(0xC0)
    return bytes(out)


class Capture:
    def __init__(self, path, freq, gain):
        self.f = open(path, "wb")
        self.p = subprocess.Popen(["rtl_sdr", "-f", str(freq), "-s", str(FS), "-g", str(gain), "-b", "16384", "-"],
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.n = 0
        self.clock = []		# (host time, bytes so far)
        self.t = threading.Thread(target=self.run, daemon=True)
        self.t.start()

    def run(self):
        while True:
            b = self.p.stdout.read(16384)
            if not b:
                return
            self.f.write(b)
            self.n += len(b)
            self.clock.append((time.monotonic(), self.n))

    def stop(self):
        self.p.terminate()
        self.p.wait()
        self.t.join(2)
        self.f.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sdr-freq", type=int, required=True)
    ap.add_argument("--gain", type=float, required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--modes", default="0,1,2,3,4,5,6,7")
    ap.add_argument("--short", type=int, default=2)
    ap.add_argument("--long", type=int, default=2)
    ap.add_argument("--quiet", type=float, default=3.0)
    ap.add_argument("--radio", default="/dev/ttyUSB0")
    ap.add_argument("--tx-freq", type=int, default=FREQ, choices=FREQS)
    ap.add_argument("--power", type=int, default=0)
    ap.add_argument("--aprs-power", type=int, default=None)
    a = ap.parse_args()

    d = R.DebugLink(a.radio)
    kv = d.view(["core", "aprs_set", "aprs", "pkt"])
    call = kv.get("pkt.l2_me", "")
    if not call:
        print("refused: the radio has no callsign (pkt.l2_me)")
        return 2
    if int(kv["rx_hz"]) != a.tx_freq or int(kv["tx_hz"]) != a.tx_freq or kv["mode"] != "packet":
        print(f"refused: rx {kv['rx_hz']} tx {kv['tx_hz']} mode {kv['mode']}")
        return 2
    saved = {"aprs_power": int(kv["set.aprs_power"]), "power": int(kv["power"]), "kiss": int(kv["set.aprs_kiss"]),
             "pkt_mode": int(kv["aprs.pkt_mode"])}
    print("saved", saved, "call", call, "pkt_mode", kv["aprs.pkt_mode"], flush=True)

    def poll():
        t0 = time.monotonic()
        _, r = d.request(R.GET_VIEW, bytes([0]) + struct.pack("<HH", 0, 200) + b"last_tx_ms")
        t1 = time.monotonic()
        fw = struct.unpack_from("<I", r)[0]
        kv = R.parse_kv(r[5:].decode("ascii", "replace"))
        return (t0 + t1) / 2, fw, int(kv.get("last_tx_ms", 0))

    frames = []
    cap = None
    try:
        d.power_level(a.power)
        if a.aprs_power is not None:
            d.aprs_set("power", a.aprs_power)	# packet keys at APRS's power: n = level n - 1
        d.aprs_set("kiss", 1)
        time.sleep(0.5)
        cap = Capture(a.out + ".u8", a.sdr_freq, a.gain)
        time.sleep(1.0 + a.quiet)		# tuner settles, then a quiet stretch: the noise floor
        t_quiet = (time.monotonic() - a.quiet, time.monotonic())
        for m in [int(x) for x in a.modes.split(",")]:
            d.s.write(kiss(0x06, bytes([16 + m])))	# SETHW: mode m until a restart, a channel change or another SETHW
            d.s.flush()
            time.sleep(1.0)
            pm = d.view(["aprs"]).get("aprs.pkt_mode")
            if pm != str(m) and not (m == 0 and pm == "15"):	# 9600G: the view reports its own modem number
                print(f"mode {m}: radio reports pkt_mode {pm}, skipped")
                continue
            for kind, n in (("short", a.short), ("long", a.long)):
                for i in range(n):
                    info = b">rf test" if kind == "short" else (f">rf harmonics test mode {m} " .encode() +
                                                                 b"0123456789ABCDEF" * 8)[:128]
                    t, fw, last0 = poll()
                    t_send = time.monotonic()
                    d.s.write(kiss(0x00, ui_frame(call, "APZTST", info)))
                    d.s.flush()
                    down = None
                    end = t_send + 8.0
                    while time.monotonic() < end:
                        t, fw, last = poll()
                        if last != last0:
                            down = t - (fw - last) / 1000.0	# host time of key-down, from the firmware clock
                            break
                        time.sleep(0.03)
                    up = None
                    frames.append({"pkt_mode_view": pm, "mode": m, "kind": kind, "send": t_send, "up": up, "down": down,
                                   "fw_minus_host": None})
                    print(f"mode {m} {kind}: key-down {None if down is None else round(down - t_send, 3)} s after send",
                          flush=True)
                    L = LEN.get((m, kind), 1.3)
                    t_end = (down if down is not None else time.monotonic()) + L
                    time.sleep(max(0.4, t_end + GAP * L - time.monotonic()))
        time.sleep(1.0)
    finally:
        if cap:
            cap.stop()
        d.s.write(kiss(0x06, bytes([16 + saved["pkt_mode"]])))	# the channel's own mode: the override ends
        d.s.flush()
        time.sleep(1.0)
        d.aprs_set("kiss", saved["kiss"])
        d.power_level(saved["power"])
        for _ in range(5):	# checked: a set sent straight after the others has been lost
            d.aprs_set("power", saved["aprs_power"])
            d.aprs_set("kiss", saved["kiss"])
            time.sleep(0.3)
            v = d.view(["aprs_set"])
            if int(v["set.aprs_power"]) == saved["aprs_power"] and int(v["set.aprs_kiss"]) == saved["kiss"]:
                break
        kv = d.view(["core", "aprs_set", "aprs"])
        print("restored: aprs_power", kv["set.aprs_power"], "power", kv["power"], "kiss", kv["set.aprs_kiss"],
              "pkt_mode", kv["aprs.pkt_mode"],
              "override", kv["aprs.pkt_override"], flush=True)
    Path(a.out + ".json").write_text(json.dumps({
        "fs": FS, "sdr_freq": a.sdr_freq, "tx_freq": a.tx_freq, "gain": a.gain, "power": a.power,
        "clock": cap.clock[:: max(1, len(cap.clock) // 2000)] + cap.clock[-1:], "quiet": t_quiet, "frames": frames}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
