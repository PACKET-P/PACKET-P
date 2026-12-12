#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Lines near the carrier per mode, in dBc, from one capture.py capture at the fundamental.

  lines.py PREFIX [--levels]

Bursts found by energy; per mode, a Welch PSD (8192 points, 125 Hz) over its bursts less the quiet stretch's floor.
The carrier's power is the excess within +-15 kHz; each line is 5 bins around a peak 15-250 kHz out that stands 3x
over the floor, against it. Lines are the strongest four, 5 bins apart at least. --levels first prints each frame's
mean power, strongest sample and clipped share: a level that steps during a run means the coupling moved (or the
power did), and the run's dBc still hold but not its comparison with other runs' absolute levels."""
import io
import contextlib
import sys
import numpy as np
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import harmonics as A  # noqa: E402


def main():
    run = sys.argv[1]
    with contextlib.redirect_stdout(io.StringIO()):
        geo = A.bursts_h1(run)
    j, x, t2s = A.load(run)
    if "--levels" in sys.argv:
        for fr in j["frames"]:
            g = geo.get((fr["mode"], fr["kind"]))
            if g is None or fr["down"] is None:
                continue
            a = t2s(fr["down"]) + (g[0] + 0.02) * A.FS
            s = A.iq(x, a, a + (g[1] - 0.04) * A.FS)
            v = np.concatenate([s.real, s.imag])
            print("  %-8s %-5s power %5.1f dB  max %5.1f  clipped %.4f" % (A.NAMES[fr["mode"]], fr["kind"],
                  10 * np.log10(np.mean(np.abs(s) ** 2)), np.abs(v).max(), np.mean(np.abs(v) > 126)))
    q0, q1 = t2s(j["quiet"][0]), t2s(j["quiet"][1])
    fl, _ = A.psd([A.iq(x, q0 + 0.3 * A.FS, q1)])
    d = A.f - A.OFF
    for m in sorted({fr["mode"] for fr in j["frames"]}):
        segs = []
        for fr in j["frames"]:
            g = geo.get((fr["mode"], fr["kind"]))
            if fr["mode"] != m or g is None or fr["down"] is None:
                continue
            a = t2s(fr["down"]) + (g[0] + 0.02) * A.FS
            segs.append(A.iq(x, a, a + (g[1] - 0.04) * A.FS))
        if not segs:
            continue
        P, _ = A.psd(segs)
        ex = np.maximum(P - fl, 0)
        tot = ex[np.abs(d) < 15e3].sum()
        idx = np.flatnonzero((np.abs(d) >= 15e3) & (np.abs(d) < 250e3) & (P > 3 * fl))
        lines, used = [], []
        for i in sorted(idx, key=lambda i: -P[i]):
            if any(abs(i - u) < 5 for u in used):
                continue
            used.append(i)
            lines.append("%+.1f kHz %.1f dBc" % (d[i] / 1e3, 10 * np.log10(ex[i - 2:i + 3].sum() / tot)))
            if len(lines) == 4:
                break
        print("%-8s %s" % (A.NAMES[m], ", ".join(lines) or "no line 3x over the floor"))


if __name__ == "__main__":
    main()
