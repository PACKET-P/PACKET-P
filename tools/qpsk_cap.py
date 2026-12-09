#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""QPSK 3600 receive diagnostics on a DM-32 running a CONFIG_PKT_DIAG=y image (patch 0065): the lossless capture of the
FM receivers' input, the per-sync records and the flat switches, over the debug link.

  tools/qpsk_cap.py [--radio /dev/ttyUSB1] arm [--on bad|good|any|once]
  tools/qpsk_cap.py [--radio ...] status
  tools/qpsk_cap.py [--radio ...] read OUT.s16 [--wait 60]
  tools/qpsk_cap.py [--radio ...] flat rx|tx 0|1
  tools/qpsk_cap.py cut IN.s16 OUT.s16 --at SAMPLE [--before 4000] [--after 8000]

arm: start the capture again; it freezes a quarter of its length (about 1.3 s) after the trigger: a failed IL2P header
or frame (bad, the default), a decoded one (good), either (any), or simply when full (once). The first arm takes the
parked codec's RAM (DMR voice is off until the next boot).
read: waits until frozen, then writes OUT.s16 (8 kHz mono int16, every sample the receivers got: replay with
`tests/build/decode_raw qpsk < OUT.s16`) and OUT.json (the capture's state, the trigger's offset, and the QPSK sync
records with their offsets in OUT.s16). Prints the records.
flat: the RAM-only switches: rx = the HR_C7000's FM receive band-pass off while QPSK listens; tx = QPSK sent with no
band-pass and no pre-emphasis.
cut: a slice around a sample offset (a record's `off`, or the trigger's) for a single-burst replay."""
import argparse
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "build/rf/tools"))
import rfoundry_debug as R  # noqa: E402

# hal_afsk_t.rx_diag on the DM-32 (platform/hrc7000/hrc_afsk.c, boards/dm32/radio_dm32.c afsk_rx_regs)
REG_NAMES = ["c7_fm_bw", "c7_rf_mode", "c7_fm_dev", "fd_43", "fd_2b", "fd_7e", "fd_47", "fd_48"]


def show(q, first=None):
    print(f"syncs {q['syncs']}  switches: rx_flat {q['flags'] & 1}  tx_flat {(q['flags'] >> 1) & 1}")
    for b in q["bursts"]:
        regs = " ".join(f"{n}={v:x}" for n, v in zip(REG_NAMES, b["regs"]))
        off = "" if first is None else f" off={b['cap_at'] - first}"
        print(f"  #{b['seq']} {b['ms']} ms {b['result']:<10} peak {b['peak']:5} bytes {b['bytes']:4} fixed "
              f"{b['fixed']:3} pwr {b['pwr']} terr {b['terr']}->{b['terr_end']} rx_flat {int(b['rx_flat'])} tx_flat "
              f"{int(b['tx_flat'])}{off}  {regs}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--radio", default="/dev/ttyUSB1")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("arm")
    p.add_argument("--on", choices=["bad", "good", "any", "once"], default="bad")
    sub.add_parser("status")
    p = sub.add_parser("read")
    p.add_argument("out")
    p.add_argument("--wait", type=float, default=60.0, help="seconds to wait for the freeze (0: read now)")
    p = sub.add_parser("flat")
    p.add_argument("which", choices=["rx", "tx"])
    p.add_argument("on", type=int, choices=[0, 1])
    p = sub.add_parser("cut")
    p.add_argument("inp")
    p.add_argument("out")
    p.add_argument("--at", type=int, required=True)
    p.add_argument("--before", type=int, default=4000)
    p.add_argument("--after", type=int, default=8000)
    a = ap.parse_args()

    if a.cmd == "cut":
        raw = Path(a.inp).read_bytes()
        lo, hi = max(0, a.at - a.before), min(len(raw) // 2, a.at + a.after)
        Path(a.out).write_bytes(raw[2 * lo:2 * hi])
        print(f"{a.out}: samples {lo}..{hi}")
        return 0

    d = R.DebugLink(a.radio)
    if a.cmd == "arm":
        if a.on == "once":
            d.cap_arm(once=True)
        else:
            d.cap_arm(on=a.on)
        print(d.cap_info())
    elif a.cmd == "flat":
        d.aprs_set(f"qpsk_{a.which}_flat", a.on)
        show(d.qdiag())
    elif a.cmd == "status":
        info = d.cap_info()
        print("capture:", info)
        show(d.qdiag(), info.get("first"))
    elif a.cmd == "read":
        info, s = d.cap_dump(timeout=a.wait if a.wait > 0 else None)
        q = d.qdiag()
        out = Path(a.out)
        out.write_bytes(struct.pack(f"<{len(s)}h", *s))
        first = info["first"]
        for b in q["bursts"]:
            b["off"] = b["cap_at"] - first      # the end of the 8 ms block that held the sync; < 0: before the capture
            b["regs_named"] = dict(zip(REG_NAMES, b["regs"]))
        meta = {"capture": info, "samples": len(s), "rate": 8000, "qdiag": q}
        out.with_suffix(".json").write_text(json.dumps(meta, indent=1))
        print(f"{out}: {len(s)} samples ({len(s) / 8000:.2f} s), {info['state']}, trigger {info['why']} at "
              f"{info['trig']}")
        show(q, first)
    return 0


if __name__ == "__main__":
    sys.exit(main())
