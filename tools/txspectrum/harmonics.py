#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""The fundamental and its 2nd to 4th harmonics per packet mode, from capture.py's h1..h4 (.u8 + .json) in the current
directory.

  harmonics.py [TITLE-TAG [OUT.png]]   (numpy, matplotlib; run it where the captures are, on the VM: they are large)

H1 (the fundamental): bursts found by energy give each (mode, kind) its length and its offset from the key-up marker
(last_tx_ms). Hn: the same windows from the markers, so a harmonic below the floor is still measured where it would
be. Per harmonic and mode: Welch PSD (8192 points, 125 Hz) over the keyed windows and over the quiet stretch;
power in +-n*15 kHz around n*438.8 MHz less the floor's, and the peak bin over the floor."""
import json
import sys
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

FS = 1024000
OFF = -250000		# the signal sits 250 kHz below the tuning
N = 8192
NAMES = {0: "9600G", 1: "19200CI", 2: "9600GI", 3: "9600CI", 4: "4800GI", 5: "3600QI", 6: "1200A", 7: "1200AI"}
f = np.fft.fftshift(np.fft.fftfreq(N, 1 / FS))
win = np.hanning(N)
TAG = sys.argv[1] if len(sys.argv) > 1 else ""


def load(h):
    p = h if isinstance(h, str) else f"h{h}"
    j = json.load(open(f"{p}.json"))
    x = np.memmap(f"{p}.u8", np.uint8, "r")
    c = np.array(j["clock"])
    t2s = lambda t: np.interp(t, c[:, 0], c[:, 1] / 2.0)		# host time -> sample index
    return j, x, t2s


def iq(x, a, b):
    a, b = max(0, int(a)), min(len(x) // 2, int(b))
    v = x[2 * a:2 * b].astype(np.float32) - 127.5
    return v[0::2] + 1j * v[1::2]


def psd(segs):
    acc, n = np.zeros(N), 0
    for s in segs:
        for i in range(0, len(s) - N + 1, N // 2):
            acc += np.abs(np.fft.fftshift(np.fft.fft(s[i:i + N] * win))) ** 2
            n += 1
    return acc / max(n, 1), n


def bursts_h1(src=1):
    j, x, t2s = load(src)
    B = 1024
    nb = len(x) // 2 // B
    p = np.empty(nb)
    for i in range(0, nb, 4096):
        s = iq(x, i * B, min(nb, i + 4096) * B)
        p[i:i + len(s) // B] = (np.abs(s[:len(s) // B * B]) ** 2).reshape(-1, B).mean(1)
    thr = np.percentile(p, 20) * 30
    on = p > thr
    edges = np.flatnonzero(np.diff(on.astype(int)))
    starts = [e + 1 for e in edges if not on[e]]
    ends = [e + 1 for e in edges if on[e]]
    bs = []
    for s in starts:
        e = next((e for e in ends if e > s), None)
        if e is not None and (e - s) * B / FS > 0.02:
            bs.append((s * B, e * B))
    print(f"H1: {len(bs)} bursts found, {len(j['frames'])} frames sent")
    out = {}
    for fr in j["frames"]:
        if fr["down"] is None:
            continue
        m = t2s(fr["down"])
        cand = [b for b in bs if -0.3 * FS < b[0] - m < 0.6 * FS]
        if not cand:
            print("  no burst near", fr["mode"], fr["kind"])
            continue
        b = min(cand, key=lambda b: abs(b[0] - m))
        out.setdefault((fr["mode"], fr["kind"]), []).append(((b[0] - m) / FS, (b[1] - b[0]) / FS))
    geo = {}
    for k, v in sorted(out.items()):
        v = np.array(v)
        geo[k] = (float(np.median(v[:, 0])), float(np.median(v[:, 1])))
        print(f"  {NAMES[k[0]]:8s} {k[1]:5s}: offset {geo[k][0]*1000:6.0f} ms (spread {np.ptp(v[:,0])*1000:4.0f}),"
              f" length {geo[k][1]*1000:6.0f} ms")
    return geo


def measure(h, geo, trim=0.02):
    j, x, t2s = load(h)
    q0, q1 = t2s(j["quiet"][0]), t2s(j["quiet"][1])
    floor, nq = psd([iq(x, q0 + 0.3 * FS, q1)])
    res, spectra = {}, {}
    for m in sorted(NAMES):
        segs = []
        for fr in j["frames"]:
            g = geo.get((fr["mode"], fr["kind"]))
            if fr["mode"] != m or fr["down"] is None or g is None:
                continue
            a = t2s(fr["down"]) + (g[0] + trim) * FS
            segs.append(iq(x, a, a + (g[1] - 2 * trim) * FS))
        if not segs:
            continue
        P, n = psd(segs)
        bw = np.abs(f - OFF) <= 15000 * h
        ref = (np.abs(f - OFF) > 150000) & (np.abs(f - OFF) < 300000)	# away from the signal: gain drift check
        fl = floor * (P[ref].mean() / floor[ref].mean())			# floor scaled to this run's level away from it
        excess = (P[bw] - fl[bw]).sum()
        res[m] = {"pow_db": 10 * np.log10(max(excess, 1e-12)),
                  "snr_db": 10 * np.log10(max(P[bw].sum() / fl[bw].sum() - 1, 1e-6)),
                  "peak_db": 10 * np.log10(P[bw].max() / np.median(fl[bw])), "floor_db": 10 * np.log10(fl[bw].sum()),
                  "ffts": n, "gain_drift_db": 10 * np.log10(P[ref].mean() / floor[ref].mean())}
        spectra[m] = 10 * np.log10(P)
    return res, spectra, 10 * np.log10(floor), j["gain"]


def main():
    geo = bursts_h1()
    f0 = json.load(open("h1.json")).get("tx_freq", 438800000) / 1e6
    allr = {}
    fig, axs = plt.subplots(4, 1, figsize=(11, 15))
    for h in (1, 2, 3, 4):
        try:
            r, sp, fl, gain = measure(h, geo)
        except FileNotFoundError:
            continue
        allr[h] = (r, gain)
        ax = axs[h - 1]
        sel = np.abs(f - OFF) < (200000 if h == 1 else 120000)
        ax.plot((f[sel] - OFF) / 1e3, fl[sel], color="0.6", lw=0.8, label="quiet (floor)")
        for m, s in sp.items():
            ax.plot((f[sel] - OFF) / 1e3, s[sel], lw=0.7, label=NAMES[m])
        ax.set_title(f"H{h}: {f0*h:.1f} MHz, SDR gain {gain} dB, 500 mW, coupled (relative). " + TAG)
        ax.set_xlabel(f"kHz from {f0*h:.1f} MHz"); ax.set_ylabel("dB (uncalibrated)")
        ax.axvspan(-15 * h, 15 * h, color="y", alpha=0.08)
        ax.grid(alpha=0.3); ax.legend(fontsize=7, ncol=5)
    fig.tight_layout(); fig.savefig(sys.argv[2] if len(sys.argv) > 2 else "harmonics.png", dpi=110)

    print("\nPer mode: power in +-n*15 kHz above the floor (SNR), peak 125 Hz bin over floor; dBc rough = Hn - H1 - "
          "(gain difference), uncalibrated coupling")
    r1, g1 = allr[1]
    for h in sorted(allr):
        r, g = allr[h]
        print(f"\nH{h} ({f0*h:.1f} MHz, gain {g}):")
        for m in sorted(r):
            v = r[m]
            dbc = v["pow_db"] - r1[m]["pow_db"] - (g - g1) if h > 1 else 0.0
            lim = r1[m]["floor_db"] if h > 1 else None
            floor_dbc = v["floor_db"] - r1[m]["pow_db"] - (g - g1)
            print(f"  {NAMES[m]:8s} SNR {v['snr_db']:6.1f} dB  peak {v['peak_db']:5.1f} dB  "
                  + (f"rough {dbc:6.1f} dBc  (floor at {floor_dbc:6.1f} dBc)" if h > 1 else f"fundamental")
                  + f"  [{v['ffts']} FFTs, level shift away from signal {v['gain_drift_db']:+.1f} dB]")
    json.dump({str(h): allr[h][0] for h in allr}, open("results.json", "w"), indent=1)


if __name__ == "__main__":
    main()
