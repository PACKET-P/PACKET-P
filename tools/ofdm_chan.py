#!/usr/bin/env python3
"""A channel for the OFDM-FM interop runs (tools/ofdm_interop.sh, on the build VM: needs numpy and scipy).
  ofdm_chan.py IN OUT [--gain G] [--dc D] [--ppm P] [--snr DB] [--lpf] [--seed N]
IN is a WAV (any rate) or raw int16 at 24 kHz (.s16); OUT is a 48 kHz WAV (.wav) or raw int16 at 24 kHz (.s16).
--ppm resamples by 1 + P/1e6 (the sender's clock against the receiver's), --lpf is the DM-32's receive chain
(2-pole Butterworth, -3 dB at 6 kHz, applied at 24 kHz), --snr adds white noise against the bursts' mean power
over the 24 kHz band. Order: resample, low-pass, noise, gain, DC.
"""
import argparse
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly, butter, lfilter

ap = argparse.ArgumentParser()
ap.add_argument("inp")
ap.add_argument("out")
ap.add_argument("--gain", type=float, default=1.0)
ap.add_argument("--dc", type=float, default=0.0)
ap.add_argument("--ppm", type=float, default=0.0)
ap.add_argument("--snr", type=float, default=None)
ap.add_argument("--lpf", action="store_true")
ap.add_argument("--seed", type=int, default=1)
a = ap.parse_args()

if a.inp.endswith(".wav"):
	rate, x = wavfile.read(a.inp)
	x = x.astype(np.float64) * (32768.0 if x.dtype != np.int16 else 1.0)
	if x.ndim > 1:
		x = x[:, 0]
	g = np.gcd(rate, 24000)
	x = resample_poly(x, 24000 // g, rate // g)
else:
	x = np.fromfile(a.inp, dtype=np.int16).astype(np.float64)

if a.ppm:
	ratio = 1.0 + a.ppm * 1e-6	# their samples per ours
	t = np.arange(int(len(x) / ratio) - 40) * ratio
	k0 = np.floor(t).astype(np.int64)
	y = np.zeros(len(t))
	for k in range(-15, 17):
		idx = np.clip(k0 + k, 0, len(x) - 1)
		d = t - (k0 + k)
		y += x[idx] * np.sinc(d) * (0.5 + 0.5 * np.cos(np.pi * d / 16.5))
	x = y
if a.lpf:
	b, aa = butter(2, 6000 / 12000)
	x = lfilter(b, aa, x)
if a.snr is not None:
	on = np.abs(x) > 1
	p = np.mean(x[on] ** 2) if on.any() else 0.0
	rng = np.random.default_rng(a.seed)
	x = x + rng.normal(0, np.sqrt(p / 10 ** (a.snr / 10)), len(x))
x = x * a.gain + a.dc

if a.out.endswith(".wav"):
	y = resample_poly(x, 2, 1)
	wavfile.write(a.out, 48000, np.clip(np.round(y), -32768, 32767).astype(np.int16))
else:
	np.clip(np.round(x), -32768, 32767).astype(np.int16).tofile(a.out)
