#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Cross-check our modulators with Nino's pymodem (ref/pymodem): each WAV from tests/build/wav is upsampled to
48 kHz (the analog signal our 8 kHz samples stand for) and decoded with pymodem's own NinoTNC config.
Run on the VM (needs numpy, scipy): tools/vm.sh 'make -s -C tests RUN= test >/dev/null; python3 tools/pymodem_check.py'
"""
import os, subprocess, sys
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PYM = os.path.join(ROOT, "ref", "pymodem")
CASES = [("gfsk4800.wav", "fsk_4800.json"), ("qpsk3600.wav", "qpsk_3600.json")]
fail = 0
for wav, cfg in CASES:
    src = os.path.join(ROOT, "tests", "build", "wav", wav)
    rate, x = wavfile.read(src)
    y = resample_poly(x.astype(np.float64), 48000 // rate, 1)
    y = np.concatenate([np.zeros(4800), y, np.zeros(4800)])
    out = src.replace(".wav", "_48k.wav")
    wavfile.write(out, 48000, np.clip(y, -32768, 32767).astype(np.int16))
    r = subprocess.run([sys.executable, "pymodem.py", os.path.join("configs", cfg), out], cwd=PYM,
                       capture_output=True, text=True)
    text = r.stdout + r.stderr
    print("=== %s with pymodem %s" % (wav, cfg))
    print("\n".join(l for l in text.splitlines()[-25:]))
