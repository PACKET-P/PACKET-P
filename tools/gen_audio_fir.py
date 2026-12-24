#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""The software modulator's audio filters (platform/hrc7000/air_softtx.c, audio_fir): 8 kHz PCM to 32 kHz with
pre-emphasis, |1 + j 2 pi f 750 us| ^ a to 3 kHz, a = 1 for the 1200 baud tones (as an FM radio's microphone path) and
0.5 for QPSK 3600 (heard by a flat receiver and a de-emphasized one alike). Unity gain at REF Hz.
Prints the C tables: four phases of 12 taps, Q13, the newest sample first."""
import numpy as np

FS, L, N = 32000, 4, 48


def design(a, ref):
    f = np.r_[np.linspace(0, 3000, 200), np.linspace(5000, 16000, 400)]
    h = np.where(f <= 3000, np.abs(1 + 2j * np.pi * f * 750e-6) ** a, 0) / np.abs(1 + 2j * np.pi * ref * 750e-6) ** a
    h = np.where(f <= 3000, h / np.sinc(f / FS) ** 2, 0)	# the ticks' straight lines between the 32 kHz points
    w = np.where(f <= 3000, 1.0, 1.0)
    n = np.arange(N // 2) + 0.5
    m = 2 * np.cos(2 * np.pi * np.outer(f, n) / FS)
    c = np.linalg.lstsq(m * w[:, None], h * w, rcond=None)[0]
    t = np.r_[c[::-1], c]
    return np.round(t * L * 8192).astype(int)


if __name__ == "__main__":
    for name, a, ref in (("tones", 1.0, 2200), ("QPSK", 0.5, 1650)):
        t = design(a, ref)
        g = lambda f: 20 * np.log10(abs(np.sum(t * np.exp(-2j * np.pi * f * np.arange(N) / FS))) / L / 8192)
        print("\t// %s: %s" % (name, ", ".join("%+.1f dB at %d" % (g(f), f) for f in (300, 1200, 1650, 2200, 2800, 5200, 5800, 7200))))
        print("\t{ " + ", ".join("{ " + ", ".join(str(v) for v in t[p::L]) + " }" for p in range(L)) + " },")
        print("\t// worst sum of |taps| %.2f" % (max(abs(t[p::L]).sum() for p in range(L)) / 8192))
