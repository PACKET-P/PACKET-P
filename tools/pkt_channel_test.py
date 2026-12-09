#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""On air: a PACKET channel on the DM-32 against the MMDVM_HS hat (PACKET-HS-7021 firmware) on the channel's frequency.

  tools/pkt_channel_test.py [--n 5] [--radio /dev/ttyUSB0] [--hat /dev/ttyACM0] [--call 2E0SIP-7]

The radio's selected channel (an FM channel on the hat's frequency) is made a PACKET channel for the test (a temporary
mode change, C4FSK) and the APRS frequency is moved away (144.800, nothing sent there), so what arrives proves the
channel route. Checks: frames each way, a connected-mode frame (SABM: no PID) each way through KISS, a KISS SETHW
override to GFSK 4800 and frames each way in it. Everything is put back at the end (APRS frequency and KISS setting,
the channel's mode, the hat's mode)."""
import argparse
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "build/rf/tools"))
sys.path.insert(0, str(ROOT.parent / "PACKET-HS-7021/tools"))
import rfoundry_debug as R  # noqa: E402
import hsctl  # noqa: E402

ok_all = True


def check(cond, what):
    global ok_all
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    ok_all = ok_all and cond


def sabm(src, dst):
    a = hsctl.addr(dst, cmd=True) + hsctl.addr(src, last=True)
    return a + bytes([0x3F])	# SABM with P: control only, no PID


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n", type=int, default=5)
    ap.add_argument("--radio", default="/dev/ttyUSB0")
    ap.add_argument("--hat", default="/dev/ttyACM0")
    ap.add_argument("--call", default="2E0SIP-7", help="the radio's callsign (KISS frames must come from it)")
    a = ap.parse_args()
    d = R.DebugLink(a.radio)
    k = hsctl.Kiss(a.hat)
    k.drain(0.3)
    st = d.view(["aprs_set", "aprs"])
    saved = {"region": st.get("set.aprs_region"), "freq": int(st.get("aprs.freq_hz", 0)), "kiss": st.get("set.aprs_kiss")}
    show = k.cfg("SHOW") or ""
    hat_mode = int(dict(x.split("=", 1) for x in show.split() if "=" in x).get("mode", 3))

    def radio(*keys):
        kv = d.view()
        return [kv.get(x) for x in keys]

    def kiss_to_radio(cmd, payload):
        d.s.write(hsctl.kiss_encode(cmd, payload))
        d.s.flush()

    def hat_heard(t):
        out = []
        end = time.monotonic() + t
        while time.monotonic() < end:
            out += [f[1:] for f in k.poll(0.05) if f[0] == 0]
        return out

    # Only on the hat's frequency: never transmit test frames anywhere else (a calling channel, say)
    hat_hz = int(dict(x.split("=", 1) for x in show.split() if "=" in x).get("freq", 0))
    rx_freq = int(radio("rx_hz")[0])
    if hat_hz == 0 or rx_freq != hat_hz:
        print(f"refused: the radio is on {rx_freq} Hz, the hat on {hat_hz} Hz; select a channel on the hat's frequency")
        return 2
    try:
        d.aprs_set("freq_hz", 144800000)
        d.aprs_set("region", 6)
        d.aprs_set("kiss", 1)
        d.dmr_fields(mode="packet", cc=3)
        time.sleep(2.0)
        mode, pch, pmode = radio("mode", "aprs.pkt_ch", "aprs.pkt_mode")
        check(mode == "packet" and pch == "1" and pmode == "3", f"PACKET channel, C4FSK (mode={mode} pkt_ch={pch} pkt_mode={pmode}) on {rx_freq}")
        for name, hm in (("C4FSK 9600", 3), ("GFSK 4800", 4)):
            if hm == 4:
                kiss_to_radio(0x06, bytes([20]))	# SETHW 4 until restart: the channel's mode overridden
                time.sleep(2.0)
                pmode, ovr = radio("aprs.pkt_mode", "aprs.pkt_override")
                check(pmode == "4" and ovr == "1", f"KISS SETHW overrides the channel's mode (pkt_mode={pmode} override={ovr})")
            k.send(0x06, bytes([16 + hm]))
            hat_heard(1.5)
            before = int(radio("aprs.rx_frames")[0])
            for i in range(a.n):
                k.send(0x00, hsctl.ui_frame("2E0SIP-1", "APZHS1", f">{name} channel test {i}"))
                hat_heard(2.0)
            time.sleep(1.0)
            got = int(radio("aprs.rx_frames")[0]) - before
            check(got == a.n, f"{name}: hat -> radio {got}/{a.n}")
            heard = []
            for i in range(a.n):
                kiss_to_radio(0x00, hsctl.ui_frame(a.call, "APZTST", f">{name} radio channel {i}"))
                heard += hat_heard(3.0)
            n_ok = sum(1 for f in heard if f"{name} radio channel".encode() in f)
            check(n_ok == a.n, f"{name}: radio -> hat {n_ok}/{a.n}")
            # Connected mode: a SABM (no PID) through the radio's KISS and back through the hat's
            kiss_to_radio(0x00, sabm(a.call, "N0CALL"))
            heard = hat_heard(4.0)
            check(any(len(f) == 15 and f[14] == 0x3F for f in heard), f"{name}: SABM radio -> hat")
            before = int(radio("aprs.host_out")[0])
            k.send(0x00, sabm("2E0SIP-1", a.call))
            hat_heard(3.0)
            check(int(radio("aprs.host_out")[0]) > before, f"{name}: SABM hat -> radio's KISS")
    finally:
        d.clear_temporary()
        d.aprs_set("freq_hz", saved["freq"] or 438800000)
        d.aprs_set("region", int(saved["region"] or 6))
        d.aprs_set("kiss", int(saved["kiss"] or 0))
        k.send(0x06, bytes([16 + hat_mode]))
        hat_heard(0.5)
        print("restored")
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
