#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Eye diagram, FM levels and RF spectrum for each packet mode, from an RTL-SDR recording.

Usage:
    eye_plots.py RECORDING.u8 MARKS OUTDIR

RECORDING is unsigned 8-bit interleaved IQ from rtl_sdr, tuned 100 kHz above the
transmit frequency at 1.024 MS/s, for example (radio on 438.800 MHz):

    rtl_sdr -f 438900000 -s 1024000 -g 30 all.u8

MARKS is a Python list of (NinoTNC mode, start time in seconds from the start of
the file), inline or in a file, e.g. "[(6, 3.5), (7, 25.5), (5, 47.6)]". Each
mode's bursts must fall within about 20 s of its start (and before the next
mark). The radio is driven from the host while recording: set the mode and send
a few frames (for example AX.25 connect attempts) with the scripts in tools/
over the debug link. The first 4 bursts after each mark are used (EYE_BURSTS=N for more,
EYE_WINDOW_S for a longer stretch per mode; EYE_RADIO, EYE_POWER, EYE_MHZ, EYE_BUILD and EYE_DATE go in the figure's subtitle).

Writes OUTDIR/eye_<shortname>.png per mode and prints a table of the numbers.

Processing (numpy and matplotlib only):
  * mix the signal to 0 Hz, low-pass (windowed sinc, 14 kHz), decimate by 8 to
    128 kHz, in 5 s chunks from a memmap;
  * FM discriminator: angle(bb[n] conj(bb[n-1])) in Hz;
  * bursts: 2 ms mean of |bb| above 6x its 10th percentile; each burst's first
    40 ms (the software modulator's ramp after key-up) and last 5 ms are
    skipped, and so is the unmodulated carrier before unkey (where the 2 ms RMS
    deviation falls below 30% of its median);
  * the eye and the levels use the frame: the TXDELAY preamble is a repeating
    pattern (period found from its first 200 symbols) and is left out up to the
    first place the pattern breaks; 9600G's scrambled flags don't repeat, so
    there the whole burst is used. Symbol timing and (QPSK) carrier phase are
    found on the frame;
  * FSK modes: the discriminator output, less the burst's mean, is low-passed
    at 0.8x the symbol rate; the timing is the phase, at exactly the nominal
    rate, that maximises mean |f| at the symbol instants (linear interpolation
    onto the symbol grid); the carrier offset is then taken as the midpoint of
    the outer levels;
  * AFSK: the eye is the audio tone frequency, from a second discriminator on
    the band-passed (900-2500 Hz) audio, low-passed at 960 Hz;
  * QPSK: audio de-emphasised (750 us), mixed down from 1650 Hz, root-raised-
    cosine matched filter (0.25), timing by maximum energy, carrier phase from a
    fourth-power estimate per burst;
  * peak deviation: 99.9th percentile of |f| (FSK: the filtered discriminator
    over the frame; AFSK and QPSK: 5 kHz low-pass over the whole burst);
  * spectrum: Welch (Hann, 50% overlap) of the 1.024 MS/s IQ mixed to 0 Hz,
    over the whole bursts (32768 points) and over the frames (4096); 99%
    occupied bandwidth within +-30 kHz after subtracting the noise floor.
"""

import ast
import os
import sys

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.collections import LineCollection

FS = 1024000
FOFF = 100000          # tuned this far above the signal
DEC = 8
FS2 = FS // DEC        # 128 kHz
F_RF = float(os.environ.get("EYE_MHZ", "438.800"))


# NinoTNC mode: (short name, long name, kind, symbol rate, levels)
MODES = {
    6: ("1200A", "AFSK 1200 baud, AX.25", "afsk", 1200, 2),
    7: ("1200AI", "AFSK 1200 baud, IL2Pc", "afsk", 1200, 2),
    5: ("3600QI", "QPSK 3600 bit/s (1800 baud, 1650 Hz carrier, RRC 0.25), IL2Pc", "qpsk", 1800, 4),
    4: ("4800GI", "GFSK 4800 baud (BT 0.5, ±1200 Hz), IL2Pc", "fsk", 4800, 2),
    3: ("9600CI", "C4FSK 9600 bit/s (4800 baud), IL2Pc", "fsk", 4800, 4),
    2: ("9600GI", "GFSK 9600 baud (BT 0.5, ±3 kHz), IL2Pc", "fsk", 9600, 2),
    1: ("19200CI", "C4FSK 19200 bit/s (9600 baud), IL2Pc", "fsk", 9600, 4),
    0: ("9600G", "GFSK 9600 baud, AX.25 (G3RUH)", "fsk", 9600, 2),
}

SKIP_START = 0.040
SKIP_END = 0.005
NBURSTS = int(os.environ.get("EYE_BURSTS", "4"))         # the first N bursts after each mark
WINDOW_S = float(os.environ.get("EYE_WINDOW_S", "21"))    # a mode's bursts within this many seconds of its mark
TITLE2 = ("Transmitted by a %s (PACKET/P build %s) at %s on %.3f MHz; "
          "received with an RTL-SDR at 1.024 MS/s, FM-demodulated in software; %d bursts, %s"
          % (os.environ.get("EYE_RADIO", "DM-32UV"), os.environ.get("EYE_BUILD", "p73"),
             os.environ.get("EYE_POWER", "500 mW"), F_RF, NBURSTS, os.environ.get("EYE_DATE", "2026-12-09")))


# ---------------------------------------------------------------- filters

def lowpass_taps(fc, fs, n):
    """Hamming-windowed sinc low-pass, n taps (odd), unity DC gain."""
    m = np.arange(n) - (n - 1) / 2
    h = np.sinc(m * 2 * fc / fs) * np.hamming(n)
    return h / h.sum()


def fftfilt(x, h):
    """Linear convolution, same length and alignment as x (h odd, centred)."""
    n = len(x) + len(h) - 1
    nf = 1 << (n - 1).bit_length()
    y = np.fft.ifft(np.fft.fft(x, nf) * np.fft.fft(h, nf))[:n]
    if not np.iscomplexobj(x):
        y = y.real
    d = (len(h) - 1) // 2
    return y[d:d + len(x)]


def rrc_taps(alpha, sps, span):
    t = np.arange(-span * sps, span * sps + 1) / sps
    h = np.empty_like(t)
    for i, ti in enumerate(t):
        if abs(ti) < 1e-9:
            h[i] = 1 - alpha + 4 * alpha / np.pi
        elif abs(abs(ti) - 1 / (4 * alpha)) < 1e-9:
            h[i] = alpha / np.sqrt(2) * ((1 + 2 / np.pi) * np.sin(np.pi / (4 * alpha))
                                         + (1 - 2 / np.pi) * np.cos(np.pi / (4 * alpha)))
        else:
            h[i] = ((np.sin(np.pi * ti * (1 - alpha)) + 4 * alpha * ti * np.cos(np.pi * ti * (1 + alpha)))
                    / (np.pi * ti * (1 - (4 * alpha * ti) ** 2)))
    return h / np.sqrt(np.sum(h ** 2))


# ---------------------------------------------------------------- baseband

def baseband(path):
    """Whole recording at 128 kHz, complex64, centred on the signal."""
    raw = np.memmap(path, dtype=np.uint8, mode="r")
    n_all = len(raw) // 2
    h = lowpass_taps(14000, FS, 193)
    half = 96
    chunk = 5 * FS
    ov = 200
    out = []
    for s in range(0, n_all, chunk):
        e = min(n_all, s + chunk)
        k0 = (s + DEC - 1) // DEC
        k1 = (e + DEC - 1) // DEC
        a = max(0, k0 * DEC - half - ov)
        b = min(n_all, (k1 - 1) * DEC + half + 1 + ov)
        x = raw[2 * a:2 * b].astype(np.float32) - 127.5
        z = (x[0::2] + 1j * x[1::2]).astype(np.complex64)
        z *= np.exp(2j * np.pi * FOFF * (np.arange(a, b) % FS) / FS).astype(np.complex64)
        # pad so every output's full window exists, then polyphase decimate
        pre = half - (k0 * DEC - a) if k0 * DEC - a < half else 0
        z = np.concatenate([np.zeros(pre, np.complex64), z, np.zeros(2 * half + DEC, np.complex64)])
        base = k0 * DEC - a + pre - half   # index in z of the first output's window start
        nout = k1 - k0
        y = np.zeros(nout, np.complex64)
        for j in range(193):
            y += np.float32(h[j]) * z[base + j: base + j + DEC * nout: DEC][:nout]
        out.append(y)
    return np.concatenate(out)


def discriminator(bb):
    f = np.zeros(len(bb), np.float32)
    f[1:] = np.angle(bb[1:] * np.conj(bb[:-1])) * FS2 / (2 * np.pi)
    return f


def find_bursts(bb):
    a = np.abs(bb).astype(np.float32)
    k = int(0.002 * FS2)
    c = np.concatenate([[0], np.cumsum(a, dtype=np.float64)])
    m = np.zeros(len(a))
    m[k // 2:k // 2 + len(a) - k + 1] = (c[k:] - c[:-k]) / k
    thr = 6 * np.percentile(m[::16], 10)
    on = np.concatenate([[False], m > thr, [False]])
    d = np.diff(on.astype(np.int8))
    st = np.where(d == 1)[0]
    en = np.where(d == -1)[0]
    return [(s, e) for s, e in zip(st, en) if e - s > 0.02 * FS2]


# ---------------------------------------------------------------- timing / stats

def symbol_grid(n, sps, p):
    """Symbol instants (samples) at exactly sps, phase p, leaving room for 2-symbol traces."""
    return np.arange(p + sps, n - 2 * sps - 1, sps)


def best_phase(x, sps, metric):
    """Phase (samples) of the symbol grid at exactly sps maximising metric(samples)."""
    best = (-1e30, 0.0)
    idx = np.arange(len(x))
    for p in np.linspace(0, sps, 64, endpoint=False):
        v = metric(np.interp(symbol_grid(len(x), sps, p), idx, x))
        if v > best[0]:
            best = (v, p)
    return best[1]


def eye_traces(x, sps, t, npts=81):
    """2-symbol traces of x, one per symbol instant t[i], with instants at 0.5 and 1.5."""
    u = np.linspace(0, 2, npts)
    tt = (t - 0.5 * sps)[:, None] + u[None, :] * sps
    return u, np.interp(tt.ravel(), np.arange(len(x)), x).reshape(tt.shape)


def preamble_end(dec, lmax=32):
    """Index of the first symbol after a periodic preamble (0 if there is none).

    The preamble (TXDELAY) is a repeating pattern: find the period L that best
    predicts the opening symbols, then the first place where it stops."""
    n = len(dec)
    head = min(200, n // 2)
    best_l, best_m = 0, 0.0
    for l in range(1, lmax + 1):
        m = np.mean(dec[l:head] == dec[:head - l])
        if m > best_m + 1e-9:
            best_l, best_m = l, m
    if best_m < 0.9:
        return 0
    mism = np.concatenate([np.zeros(best_l, bool), dec[best_l:] != dec[:-best_l]])
    c = np.concatenate([[0], np.cumsum(mism)])
    for i in range(n - 16):
        if c[i + 16] - c[i] >= 6:     # isolated glitches give 2 per bad symbol
            return i + int(np.argmax(mism[i:i + 16]))
    return 0


def kmeans1d(v, init, it=30):
    c = np.array(init, float)
    for _ in range(it):
        lab = np.argmin(np.abs(v[:, None] - c[None, :]), axis=1)
        for i in range(len(c)):
            if np.any(lab == i):
                c[i] = v[lab == i].mean()
    lab = np.argmin(np.abs(v[:, None] - c[None, :]), axis=1)
    return c, lab


def cluster_stats(v, nlev):
    a = np.percentile(np.abs(v), 90)
    init = [-a, a] if nlev == 2 else [-a, -a / 3, a / 3, a]
    c, lab = kmeans1d(v, init)
    o = np.argsort(c)
    s = np.array([v[lab == i].std() for i in o])
    n = np.array([np.sum(lab == i) for i in o])
    return c[o], s, n


# ---------------------------------------------------------------- spectrum

def spectrum(path, segs, nfft):
    """Welch PSD (Hann, 50% overlap) of the raw IQ, mixed to 0 Hz, over 128 kHz index ranges.

    Returns frequencies, PSD and the 99% occupied band (lo, hi), measured within
    +-30 kHz after subtracting the noise floor (median PSD 35-55 kHz away)."""
    raw = np.memmap(path, dtype=np.uint8, mode="r")
    w = np.hanning(nfft).astype(np.float32)
    acc = np.zeros(nfft)
    cnt = 0
    for s, e in segs:
        a, b = s * DEC, e * DEC
        x = raw[2 * a:2 * b].astype(np.float32) - 127.5
        z = (x[0::2] + 1j * x[1::2]).astype(np.complex64)
        z *= np.exp(2j * np.pi * FOFF * (np.arange(a, b) % FS) / FS).astype(np.complex64)
        for i in range(0, len(z) - nfft + 1, nfft // 2):
            acc += np.abs(np.fft.fft(z[i:i + nfft] * w)) ** 2
            cnt += 1
    psd = np.fft.fftshift(acc / max(cnt, 1))
    fr = np.fft.fftshift(np.fft.fftfreq(nfft, 1 / FS))
    noise = np.median(psd[(np.abs(fr) > 35000) & (np.abs(fr) < 55000)])
    band = np.abs(fr) <= 30000
    p = np.clip(psd[band] - noise, 0, None)
    c = np.cumsum(p) / p.sum()
    fb = fr[band]
    return fr, psd, fb[np.searchsorted(c, 0.005)], fb[np.searchsorted(c, 0.995)]


# ---------------------------------------------------------------- per-burst analysis

def modulated_region(f):
    """First and last sample where the FM signal carries modulation.

    The carrier comes up before the modulator starts and stays up, unmodulated,
    while the transmitter ramps down; neither belongs in an eye diagram."""
    g = fftfilt(f - np.median(f), lowpass_taps(5000, FS2, 129))
    k = int(0.002 * FS2)
    env = np.sqrt(np.convolve(g ** 2, np.ones(k) / k, "same"))
    on = np.where(env > 0.3 * np.median(env))[0]
    return on[0] + k // 2, on[-1] - k // 2


def demod_burst(f, kind, rs):
    """Eye signal for one burst: (x, t, sym, dec) with x real for FSK/AFSK, complex for QPSK.

    x is aligned with f (same length); t are the symbol instants inside the
    modulated part; sym the values there, dec the symbol decisions."""
    sps = FS2 / rs
    ms, me = modulated_region(f)
    ms = max(ms, int(0.012 * FS2))         # clear of the filters' start-up
    me = min(me, len(f) - int(0.012 * FS2))
    if kind == "fsk":
        x = fftfilt(f - np.mean(f[ms:me]), lowpass_taps(0.8 * rs, FS2, 2 * int(4 * sps) + 1))
        metric = lambda v: np.mean(np.abs(v))
    elif kind == "afsk":
        a = f - np.mean(f[ms:me])
        nb = 2 * int(0.004 * FS2) + 1
        a = fftfilt(a, lowpass_taps(2500, FS2, nb) - lowpass_taps(900, FS2, nb))
        A = np.fft.fft(a)
        n = len(a)
        A[n // 2 + 1:] = 0
        A[1:(n + 1) // 2] *= 2
        an = np.fft.ifft(A)
        x = np.zeros(n)
        x[1:] = np.angle(an[1:] * np.conj(an[:-1])) * FS2 / (2 * np.pi)
        x = fftfilt(x, lowpass_taps(0.8 * rs, FS2, 2 * int(3 * sps) + 1))
        metric = lambda v: np.mean(np.abs(v - 1700))
    else:
        a = f - np.mean(f[ms:me])
        k = 1 - np.exp(-1 / (FS2 * 750e-6))   # 750 us de-emphasis
        y = np.empty_like(a)
        acc = 0.0
        for i in range(len(a)):
            acc += k * (a[i] - acc)
            y[i] = acc
        z = y * np.exp(-2j * np.pi * 1650.0 * np.arange(len(y)) / FS2)
        x = fftfilt(z, rrc_taps(0.25, sps, 8))
        metric = np.mean
    idx = np.arange(len(x))

    def timing(a, b):
        sub = x[a:b]
        p = best_phase(np.abs(sub) ** 2 if kind == "qpsk" else sub, sps, metric)
        return symbol_grid(len(sub), sps, p) + a

    # pass 1 over the whole modulated part finds the end of the preamble; pass 2
    # times (and for QPSK phases) the burst on the frame alone, since a
    # preamble of two tones says little about the channel's response to data
    t = timing(ms, me)
    npre = preamble_end(_decide(x, t, kind)[1])
    fs_ = ms
    if npre:
        fs_ = int(t[npre] - 0.5 * sps)
        t = timing(fs_, me)
    if kind == "qpsk":
        sym = np.interp(t, idx, x.real) + 1j * np.interp(t, idx, x.imag)
        rot = np.exp(-1j * (np.angle(np.sum(sym ** 4)) - np.pi) / 4)   # 4th-power phase
        scale = 1 / np.sqrt(np.mean(np.abs(sym) ** 2) / 2)          # ideal points at (+-1, +-1)
        x = x * rot * scale
        sym = sym * rot * scale
        dec = (sym.real > 0) * 2 + (sym.imag > 0)
    else:
        sym, dec = _decide(x, t, kind)
    return x, t, sym, npre, (ms, me)


def _decide(x, t, kind):
    idx = np.arange(len(x))
    if kind == "qpsk":
        sym = np.interp(t, idx, x.real) + 1j * np.interp(t, idx, x.imag)
        sym = sym * np.exp(-1j * (np.angle(np.sum(sym ** 4)) - np.pi) / 4)
        return sym, (sym.real > 0) * 2 + (sym.imag > 0)
    sym = np.interp(t, idx, x)
    if kind == "afsk":
        return sym, (sym > 1700).astype(int)
    a = np.percentile(np.abs(sym), 90)
    return sym, np.digitize(sym, [-2 * a / 3, 0, 2 * a / 3])


# ---------------------------------------------------------------- per-mode analysis

def analyse(bb, segs, kind, rs, nlev):
    sps = FS2 / rs
    out = {"traces": [], "syms": [], "offs": [], "rf": [], "whole": [], "frame": [],
           "nframe": [], "npre": [], "tail": []}
    hrf = lowpass_taps(5000, FS2, 129)
    for s, e in segs:
        f = discriminator(bb[s - 1:e])[1:].astype(np.float64)
        x, t, sym, npre, (ms, me) = demod_burst(f, kind, rs)
        off = np.mean(f[ms:me])
        if kind == "fsk":
            # the carrier is midway between the outer levels (the mean of a
            # short random frame wanders by tens of Hz)
            c = cluster_stats(sym, nlev)[0]
            mid = (c[0] + c[-1]) / 2
            x, sym, off = x - mid, sym - mid, off + mid
        u, tr = eye_traces(x.real, sps, t)
        out["traces"].append(tr)
        out["syms"].append(sym)
        out["offs"].append(off)
        out["rf"].append(fftfilt(f - off, hrf)[ms:me])
        out["whole"].append((s + ms, s + me))
        out["frame"].append((s + int(t[0] - sps), s + int(t[-1] + sps)))
        out["nframe"].append(len(t))
        out["npre"].append(npre)
        out["tail"].append((len(f) - me) / FS2)
    r = {"u": u, "traces": np.vstack(out["traces"]), "offset": float(np.mean(out["offs"])),
         "whole": out["whole"], "frame": out["frame"], "nframe": out["nframe"],
         "npre": out["npre"], "tail": out["tail"]}
    rf = np.concatenate(out["rf"])
    r["peak"] = float(np.percentile(np.abs(rf), 99.9))
    syms = np.concatenate(out["syms"])
    if kind == "fsk":
        r["syms"] = syms
        c, s, n = cluster_stats(syms, nlev)
        r.update(centres=c, stds=s, dev=float((c[-1] - c[0]) / 2),
                 open=float((c[-1] - c[0]) / (s[-1] + s[0])), lp=0.8 * rs)
        if nlev == 4:
            r["open_adj"] = float(min((c[i + 1] - c[i]) / (s[i + 1] + s[i]) for i in range(3)))
            r["ratio"] = float((c[2] - c[1]) / (c[3] - c[0]))
        # peak deviation of the FSK signal: filtered discriminator, as for the eye
        r["peak"] = float(np.percentile(np.abs(r["traces"]), 99.9))
    elif kind == "afsk":
        r["syms"] = syms
        r["rfdev"] = rf
        c, s, n = cluster_stats(syms - 1700, 2)
        r.update(centres=c + 1700, stds=s, open=float((c[1] - c[0]) / (s[1] + s[0])), lp=0.8 * rs)
    else:
        r["iq"] = syms
        r["rfdev"] = rf
        opens = []
        for v in (syms.real, syms.imag):
            c, s, n = cluster_stats(v, 2)
            opens.append((c[1] - c[0]) / (s[1] + s[0]))
        ref = np.sign(syms.real) + 1j * np.sign(syms.imag)
        r.update(open=float(np.mean(opens)),
                 evm=float(np.sqrt(np.mean(np.abs(syms - ref) ** 2) / 2)))
    return r


# ---------------------------------------------------------------- plotting

BLUE = "#1f5fa8"
RED = "#c0392b"
GREY = "#888888"


def draw_eye(ax, u, traces, maxn=8000):
    if len(traces) > maxn:
        traces = traces[np.random.RandomState(1).choice(len(traces), maxn, replace=False)]
    segs = np.stack([np.broadcast_to(u, traces.shape), traces], axis=-1)
    alpha = float(np.clip(40.0 / len(traces), 0.02, 0.3))
    ax.add_collection(LineCollection(segs, colors=BLUE, linewidths=0.6, alpha=alpha))
    ax.set_xlim(0, 2)
    lo, hi = np.percentile(traces, [0.1, 99.9])
    pad = 0.12 * (hi - lo)
    ax.set_ylim(lo - pad, hi + pad)
    ax.set_xticks([0, 0.5, 1, 1.5, 2])
    ax.axvline(0.5, color=GREY, lw=0.6, ls=":")
    ax.axvline(1.5, color=GREY, lw=0.6, ls=":")
    ax.set_xlabel("time (symbols; dotted = symbol instants)")
    ax.grid(alpha=0.25)


def plot_mode(mode, info, r, spw, spf, path):
    short, name, kind, rs, nlev = info
    nb = len(r["frame"])
    fig = plt.figure(figsize=(14, 5), dpi=100)
    fig.text(0.5, 0.965, "%s  (%s, NinoTNC mode %d)" % (name, short, mode),
             ha="center", va="center", fontsize=13, weight="bold")
    fig.text(0.5, 0.915, TITLE2, ha="center", va="center", fontsize=9.5)
    gs = fig.add_gridspec(2, 3, left=0.05, right=0.99, top=0.84, bottom=0.23,
                          wspace=0.24, hspace=0.6)
    ax1 = fig.add_subplot(gs[:, 0])
    ax3 = fig.add_subplot(gs[:, 2])
    nsym = sum(r["nframe"])

    if kind == "fsk":
        draw_eye(ax1, r["u"], r["traces"] / 1000)
        ax1.set_ylabel("frequency deviation (kHz)")
        ax1.set_title("Eye, FM discriminator, %.1f kHz low-pass (%d symbols)" % (r["lp"] / 1000, nsym),
                      fontsize=10)
        ax2 = fig.add_subplot(gs[:, 1])
        v = r["syms"] / 1000
        lim = max(4.0, np.max(np.abs(v)) * 1.1)
        ax2.hist(v, bins=161, range=(-lim, lim), color=BLUE)
        top = ax2.get_ylim()[1]
        for c in r["centres"]:
            ax2.axvline(c / 1000, color=RED, lw=0.7, ls="--")
            ax2.text(c / 1000, top * 0.98, "%+.0f Hz " % c, rotation=90, ha="right", va="top",
                     fontsize=7.5, color=RED)
        ax2.set_xlabel("frequency deviation at the symbol instants (kHz)")
        ax2.set_ylabel("symbols")
        ax2.set_title("FM levels (%d-level)" % nlev, fontsize=10)
        ax2.grid(alpha=0.25)
        txt = "symbol-instant deviation ±%.0f Hz (outer)" % r["dev"]
        if nlev == 4:
            txt += ", inner/outer %.2f" % r["ratio"]
        txt += "  |  peak deviation %.0f Hz\neye opening %.1f (outer separation / sum of std devs)" % (
            r["peak"], r["open"])
        if nlev == 4:
            txt += ", %.1f worst adjacent pair" % r["open_adj"]
    else:
        axa = fig.add_subplot(gs[0, 1])
        axb = fig.add_subplot(gs[1, 1])
        axa.hist(r["rfdev"] / 1000, bins=161, color="#7f8c8d")
        for sgn in (-1, 1):
            axa.axvline(sgn * r["peak"] / 1000, color=RED, lw=0.7, ls="--")
        axa.set_title("RF deviation, whole burst (dashed = peak ±%.0f Hz)" % r["peak"],
                      fontsize=9)
        axa.set_xlabel("kHz", fontsize=8, labelpad=1)
        if kind == "afsk":
            draw_eye(ax1, r["u"], r["traces"])
            ax1.set_ylabel("audio tone frequency (Hz)")
            ax1.set_title("Eye, audio tone frequency, %.0f Hz low-pass (%d symbols)"
                          % (r["lp"], nsym), fontsize=10)
            axb.hist(r["syms"], bins=121, color=BLUE)
            for c in r["centres"]:
                axb.axvline(c, color=RED, lw=0.7, ls="--")
            axb.set_title("Tone frequency at the symbol instants (%.0f and %.0f Hz)"
                          % tuple(r["centres"]), fontsize=9)
            axb.set_xlabel("Hz", fontsize=8, labelpad=1)
            txt = ("tones at the symbol instants %.0f / %.0f Hz  |  peak RF deviation %.0f Hz"
                   "\neye opening %.1f (tone separation / sum of std devs)" % (
                       r["centres"][0], r["centres"][1], r["peak"], r["open"]))
        else:
            draw_eye(ax1, r["u"], r["traces"])
            ax1.set_ylabel("I (ideal symbols at ±1)")
            ax1.set_title("Eye, I after the RRC matched filter (%d symbols)" % nsym, fontsize=10)
            axb.hist(r["iq"].real, bins=121, range=(-2, 2), color=BLUE, alpha=0.6, label="I")
            axb.hist(r["iq"].imag, bins=121, range=(-2, 2), color="#e67e22", alpha=0.6, label="Q")
            axb.legend(fontsize=7, loc="upper center")
            axb.set_title("I and Q at the symbol instants", fontsize=9)
            txt = ("peak RF deviation %.0f Hz\neye opening %.1f (I/Q cluster separation / sum of std devs)"
                   "  |  EVM %.0f%%" % (r["peak"], r["open"], 100 * r["evm"]))
        for ax in (axa, axb):
            ax.set_yticks([])
            ax.tick_params(labelsize=8)
            ax.grid(alpha=0.25)

    has_pre = sum(r["npre"]) > 0
    curves = [(spw, "#b0b0b0", "whole burst (mostly preamble)", 0.8), (spf, BLUE, "frame only", 1.0)]
    if not has_pre:
        curves = [(spw, BLUE, "whole burst", 1.0)]
        spf = spw
    for (fr, psd, lo, hi), col, lab, lw in curves:
        db = 10 * np.log10(psd / psd.max() + 1e-12)
        m = np.abs(fr) <= 16000
        ax3.plot(fr[m] / 1000, db[m], color=col, lw=lw, label=lab)
    for v in spf[2:]:
        ax3.axvline(v / 1000, color=RED, lw=0.8, ls="--")
    obw_f = (spf[3] - spf[2]) / 1000
    obw_w = (spw[3] - spw[2]) / 1000
    obw_txt = ("99%% OBW (dashed)\nframe %.1f kHz\nwhole burst %.1f kHz" % (obw_f, obw_w) if has_pre
               else "99%% OBW (dashed)\n%.1f kHz" % obw_w)
    ax3.text(0.97, 0.03, obw_txt,
             transform=ax3.transAxes, va="bottom", ha="right", fontsize=8.5, color=RED,
             bbox=dict(facecolor="white", edgecolor="none", alpha=0.85))
    ax3.legend(fontsize=7.5, loc="lower left")
    ax3.set_xlim(-15, 15)
    ax3.set_ylim(-80, 3)
    ax3.set_xlabel("frequency from %.3f MHz (kHz)" % F_RF)
    ax3.set_ylabel("power (dB relative to peak)")
    ax3.set_title(("RF spectrum (Welch; frame %d Hz, burst %d Hz bins)" % (
        round(FS / NFFT_FRAME), round(FS / NFFT_WHOLE))) if has_pre else
        "RF spectrum (Welch, %d Hz bins)" % round(FS / NFFT_WHOLE), fontsize=10)
    ax3.grid(alpha=0.25)

    txt += "  |  99%% OBW %.1f kHz  |  carrier offset %+.0f Hz  |  bursts used %d" % (
        obw_f, r["offset"], nb)
    fig.text(0.5, 0.068, txt, ha="center", va="bottom", fontsize=8.5, linespacing=1.4)
    what = ("the frame after the TXDELAY preamble, from all %d bursts (the preamble, " % nb if has_pre else
            "all of all %d bursts (the scrambled flag preamble looks like data, so it is kept; " % nb)
    fig.text(0.5, 0.022, "Eye and levels: " + what +
             "40 ms after key-up and the unmodulated carrier before unkey left out); "
             "carrier offset removed; timing per burst at exactly %d baud." % rs,
             ha="center", fontsize=8, color="#555555")
    fig.savefig(path, dpi=100, facecolor="white")
    plt.close(fig)


NFFT_WHOLE = 32768     # 31 Hz bins
NFFT_FRAME = 4096      # 250 Hz bins (the frames are short)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    rec, marks, outdir = sys.argv[1:]
    marks = ast.literal_eval(open(marks).read() if os.path.exists(marks) else marks)
    marks = sorted(marks, key=lambda m: m[1])
    os.makedirs(outdir, exist_ok=True)
    bb = baseband(rec)
    bursts = find_bursts(bb)
    rows = []
    for i, (mode, t0) in enumerate(marks):
        t1 = min(t0 + WINDOW_S, marks[i + 1][1] if i + 1 < len(marks) else 1e9)
        sel = [(s, e) for s, e in bursts if t0 * FS2 <= s < t1 * FS2][:NBURSTS]
        segs = [(s + int(SKIP_START * FS2), e - int(SKIP_END * FS2)) for s, e in sel]
        info = MODES[mode]
        short, name, kind, rs, nlev = info
        r = analyse(bb, segs, kind, rs, nlev)
        spw = spectrum(rec, r["whole"], NFFT_WHOLE)
        spf = spectrum(rec, r["frame"], NFFT_FRAME)
        print("mode %d %s: bursts at %s s; preamble symbols %s, frame symbols %s, "
              "unmodulated tail %s ms" % (
                  mode, short, ", ".join("%.2f" % (s / FS2) for s, e in sel), r["npre"], r["nframe"],
                  ["%.0f" % (1000 * x) for x in r["tail"]]), flush=True)
        plot_mode(mode, info, r, spw, spf, os.path.join(outdir, "eye_%s.png" % short))
        rows.append((mode, short, r, spf[3] - spf[2], spw[3] - spw[2]))

    print("\n| NinoTNC | Mode | Symbol-instant deviation | Peak deviation | Eye opening | 99% OBW frame "
          "(whole burst) | Carrier offset | Bursts |")
    print("|---|---|---|---|---|---|---|---|")
    for mode, short, r, obw, obww in rows:
        if "dev" in r:
            dev = "±%.0f Hz" % r["dev"] + (" (inner/outer %.2f)" % r["ratio"] if "ratio" in r else "")
        elif "centres" in r:
            dev = "tones %.0f / %.0f Hz" % tuple(r["centres"])
        else:
            dev = "EVM %.0f%%" % (100 * r["evm"])
        op = "%.1f" % r["open"] + (" (adjacent %.1f)" % r["open_adj"] if "open_adj" in r else "")
        print("| %d | %s | %s | %.0f Hz | %s | %.1f (%.1f) kHz | %+.0f Hz | %d |" % (
            mode, short, dev, r["peak"], op, obw / 1000, obww / 1000, r["offset"], len(r["frame"])))


if __name__ == "__main__":
    main()
