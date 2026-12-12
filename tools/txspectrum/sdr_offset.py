#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Lines far from the carrier (130 kHz+), for telling the radio's from the SDR's: capture the same frames with the SDR
tuned at two offsets above 438.8 MHz. A line from the radio stays at the same offset from the carrier; the SDR's own
stays at the same offset from its centre.

  sdr_offset.py PREFIX OFFSET_HZ     (OFFSET: where the carrier sits from the SDR's centre, e.g. -250000 or -150000)
"""
import sys, numpy as np, io, contextlib
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import harmonics as A  # noqa: E402
run, off = sys.argv[1], float(sys.argv[2])
A.OFF = off
with contextlib.redirect_stdout(io.StringIO()): geo = A.bursts_h1(run)
j, x, t2s = A.load(run)
q0, q1 = t2s(j["quiet"][0]), t2s(j["quiet"][1])
fl, _ = A.psd([A.iq(x, q0 + 0.3 * A.FS, q1)])
d = A.f - off
for m in (2, 6):
    segs = []
    for fr in j["frames"]:
        g = geo.get((fr["mode"], fr["kind"]))
        if fr["mode"] != m or g is None: continue
        a = t2s(fr["down"]) + (g[0] + 0.02) * A.FS
        segs.append(A.iq(x, a, a + (g[1] - 0.04) * A.FS))
    P, n = A.psd(segs)
    ex = np.maximum(P - fl, 0); tot = ex[np.abs(d) < 15e3].sum()
    sel = (np.abs(d) > 130e3) & (np.abs(A.f) < 480e3) & (P > 3 * fl)
    out, used = [], []
    for i in sorted(np.flatnonzero(sel), key=lambda i: -P[i]):
        if any(abs(i - u) < 5 for u in used): continue
        used.append(i)
        out.append("%+.1f kHz (SDR %+.1f) %.1f dBc" % (d[i] / 1e3, A.f[i] / 1e3,
                                                        10 * np.log10(ex[i - 2:i + 3].sum() / tot)))
        if len(out) == 5: break
    print("  %-7s %s" % (A.NAMES[m], "; ".join(out) or "none"))
