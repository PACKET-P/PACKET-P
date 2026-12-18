#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""On air, two radios running PACKET/P against each other: frames each way in each packet mode, through KISS on each
radio's serial port, counted by the other's aprs.rx_frames.

  tools/radio_pair_test.py --a /dev/ttyUSB0 --b /dev/ttyUSB1 [--b-tools DIR] [--hz 438800000] [--modes 6,7,4,5,3]

Each radio's VFO goes to --hz at its lowest power level and becomes a PACKET VFO; nothing is sent unless both read
back that frequency and their lowest level. Each radio is driven with the rfoundry_debug.py its firmware was built
with (--a-tools, --b-tools: the debug link's numbers move between pins). Afterwards each VFO, power level, mode and
KISS setting goes back as it was. Modes are NinoTNC numbers (tools/packet_modes.py): 6 1200A, 7 1200AI, 4 4800GI,
5 3600QI, 3 9600CI."""
import argparse
import importlib.util
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT.parent / "PACKET-HS-7021/tools"))
import hsctl  # noqa: E402

ok_all = True


def check(cond, what):
    global ok_all
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    ok_all = ok_all and cond


def load(tools, tag):
    spec = importlib.util.spec_from_file_location("rfoundry_debug_" + tag, Path(tools) / "rfoundry_debug.py")
    m = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str(tools))
    spec.loader.exec_module(m)
    sys.path.remove(str(tools))
    return m


class Radio:
    def __init__(self, name, port, tools):
        self.name, self.R = name, load(tools, name)
        self.d = self.R.DebugLink(port)
        v = self.d.view()
        self.saved = {k: v.get(k) for k in ("vfo", "rx_hz", "mode", "cc", "power", "set.aprs_kiss")}
        self.call = v.get("aprs.call") or ""

    def v(self, *keys):
        kv = self.d.view()
        return [kv.get(k) for k in keys]

    def packet_mode(self, mode):
        # RADIO op 31 with the build's own number for PACKET (4 before the 2bb59fe1 pin, 5 after)
        self.d.radio(self.R.OP_DMR_FIELDS, bytes([self.R.CHANNEL_MODES["packet"], mode, 0]))

    def setup(self, hz):
        self.d.vfo(True)
        time.sleep(0.5)
        self.d.vfo_set(hz)
        time.sleep(0.5)
        self.d.power_level("lowest")
        self.d.aprs_set("kiss", 1)

    def kiss(self, frame):
        self.d.s.write(hsctl.kiss_encode(0x00, frame))
        self.d.s.flush()

    def restore(self):
        s = self.saved
        try:
            self.d.dmr_fields(mode=s["mode"] if s["mode"] in self.R.CHANNEL_MODES else "fm")
            time.sleep(0.3)
            if s["rx_hz"]:
                self.d.vfo_set(int(s["rx_hz"]))
            if s["power"] is not None:
                self.d.power_level(int(s["power"]))
            self.d.aprs_set("kiss", int(s["set.aprs_kiss"] or 0))
            if s["vfo"] == "0":
                self.d.vfo(False)
            print(f"{self.name}: restored ({s['rx_hz']} Hz, power {s['power']}, {s['mode']})")
        except Exception as e:  # noqa: BLE001 - report, then go on to the other radio
            print(f"{self.name}: restore failed: {e}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--a", required=True)
    ap.add_argument("--b", required=True)
    ap.add_argument("--a-tools", default=str(ROOT / "build/rf/tools"))
    ap.add_argument("--b-tools", default=str(ROOT / "build/rf/tools"))
    ap.add_argument("--hz", type=int, default=438800000)
    ap.add_argument("--modes", default="6,7,4,5,3")
    ap.add_argument("--n", type=int, default=5)
    ap.add_argument("--gap", type=float, default=2.5, help="seconds after each frame")
    ap.add_argument("--src", default="N0CALL", help="source callsign when a radio has none")
    a = ap.parse_args()
    radios = [Radio("A", a.a, a.a_tools), Radio("B", a.b, a.b_tools)]
    try:
        for r in radios:
            r.setup(a.hz)
        time.sleep(1.0)
        for r in radios:
            hz, pw = r.v("rx_hz", "power")
            check(hz == str(a.hz) and pw == "0", f"{r.name}: {hz} Hz, power level {pw}")
        if not ok_all:
            print("refused: a radio isn't on the test frequency at its lowest power; nothing sent")
            return 2
        for mode in [int(x) for x in a.modes.split(",")]:
            for r in radios:
                r.packet_mode(mode)
            time.sleep(2.0)
            for r in radios:
                m, pm = r.v("mode", "aprs.pkt_mode")
                check(m == "packet" and pm == str(mode), f"{r.name}: PACKET, mode {pm}")
            for tx, rx in ((radios[0], radios[1]), (radios[1], radios[0])):
                before = int(rx.v("aprs.rx_frames")[0] or 0)
                for i in range(a.n):
                    tx.kiss(hsctl.ui_frame(tx.call or a.src, "APZTST", f">mode {mode} {tx.name}->{rx.name} {i}"))
                    time.sleep(a.gap)
                time.sleep(1.0)
                got = int(rx.v("aprs.rx_frames")[0] or 0) - before
                check(got == a.n, f"mode {mode}: {tx.name} -> {rx.name} {got}/{a.n}")
    finally:
        for r in radios:
            r.restore()
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
