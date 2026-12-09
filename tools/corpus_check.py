#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Our receivers on recorded reference transmissions (ref/pdn-soundmodem/samples): real NinoTNC (firmware 3.44) and
QtSoundModem recordings, and pdn-soundmodem's own transmissions (which a real NinoTNC decodes 10/10). Each file is
normalised and resampled to 8 kHz, the rate of the radio's audio paths (24 kHz for GFSK 9600 and G3RUH, its faster copy), then fed to tests/build/decode_raw.
Run on the VM: tools/vm.sh 'make -s -C tests RUN= build/decode_raw && python3 tools/corpus_check.py'
"""
import os, subprocess, sys
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = os.path.join(ROOT, "ref", "pdn-soundmodem", "samples")
DEC = os.path.join(ROOT, "tests", "build", "decode_raw")
# (file, our receiver, frames expected or None when unknown)
CASES = [
    ("ninotnc/qpsk3600.wav", "qpsk", None),
    ("qtsm/qtsm-qpsk3600.wav", "qpsk", 10),
    ("pdn/pdn-mode05-qpsk3600-50ms-48k.wav", "qpsk", 10),
    ("demo/03-qpsk3600-ax25-ui.wav", "qpsk", 1),
    ("pdn/pdn-mode04-fsk4800-il2p-50ms-48k.wav", "gfsk", 10),
    ("pdn/pdn-mode02-fsk9600-il2p-50ms-48k.wav", "gfsk9600", 10),
    ("pdn/pdn-mode00-fsk9600-50ms-48k.wav", "g3ruh", 10),
    ("demo/02-fsk9600-aprs-status.wav", "g3ruh", 1),
    ("qtsm/qtsm-ruh4800.wav", "gfsk", None),
    ("demo/04-c4fsk9600-ax25-ui.wav", "c4fsk", 1),
    ("ninotnc/afsk1200-il2p.wav", "afsk", None),
    ("pdn/pdn-mode07-afsk1200-il2p-50ms-48k.wav", "afsk", 10),
]
bad = 0
for f, mode, want in CASES:
    path = os.path.join(S, f)
    if not os.path.exists(path):
        print("%-45s missing" % f)
        continue
    rate, x = wavfile.read(path)
    if x.ndim > 1:
        x = x[:, 0]
    x = x.astype(np.float64)
    from math import gcd
    out_rate = 24000 if mode in ("gfsk9600", "g3ruh") else 8000
    g = gcd(out_rate, rate)
    y = resample_poly(x, out_rate // g, rate // g)
    pk = np.max(np.abs(y)) or 1
    y = (y * (12000 / pk)).astype(np.int16)
    r = subprocess.run([DEC, mode], input=y.tobytes(), capture_output=True)
    out = r.stdout.decode(errors="replace").strip().splitlines()
    n = int(out[-1].split()[1]) if out and out[-1].startswith("frames:") else -1
    ok = want is None or n == want
    bad += not ok
    print("%-45s %-6s %3d frames%s" % (f, mode, n, "" if want is None else " (want %d)%s" % (want, "" if ok else " SHORT")))
    for l in out[:-1][:3]:
        print("    " + l[:110])
sys.exit(1 if bad else 0)
