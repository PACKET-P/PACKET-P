#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Voice-over lines for tools/radiovideo.py, spoken by Kokoro (https://github.com/hexgrad/kokoro).

Reads {"voice": "bm_george", "lang": "b", "speed": 1.0, "lines": [{"id": ..., "text": ...}]} as JSON on stdin and
writes a tar to stdout: <id>.wav (mono, 16 bit, 24 kHz) and <id>.json {"rate", "duration", "words": [[text, start,
end], ...]} with each word's time in seconds, which radiovideo.py lines the key presses up with. radiovideo.py runs it
for the lines its cache lacks, here or over ssh (--tts-ssh), so it needs only Python 3.9+ with kokoro, numpy and its
model (fetched from Hugging Face on the first run).

  python3 -m venv tts && tts/bin/pip install torch --index-url https://download.pytorch.org/whl/cpu
  tts/bin/pip install kokoro
"""
import io
import json
import os
import sys
import tarfile
import wave

import numpy as np

RATE = 24000


def add(tar, name, data):
    info = tarfile.TarInfo(name)
    info.size = len(data)
    tar.addfile(info, io.BytesIO(data))


def main():
    # the tar alone on stdout, whatever the libraries (or programs they start, like pip) print
    out = os.fdopen(os.dup(1), "wb")
    os.dup2(2, 1)
    sys.stdout = sys.stderr
    req = json.load(sys.stdin)
    from kokoro import KPipeline
    pipe = KPipeline(lang_code=req.get("lang", "b"), repo_id="hexgrad/Kokoro-82M")
    tar = tarfile.open(fileobj=out, mode="w|")
    for line in req["lines"]:
        parts, words, t = [], [], 0.0
        for r in pipe(line["text"], voice=req["voice"], speed=float(req.get("speed", 1.0)), split_pattern=None):
            a = r.audio
            if a is None:
                continue
            a = a.detach().cpu().numpy() if hasattr(a, "detach") else np.asarray(a, dtype=np.float32)
            for tok in r.tokens or []:
                if tok.start_ts is not None:
                    end = tok.end_ts if tok.end_ts is not None else tok.start_ts
                    words.append([tok.text, round(t + tok.start_ts, 3), round(t + end, 3)])
            parts.append(a)
            t += len(a) / RATE
        audio = np.concatenate(parts) if parts else np.zeros(1, np.float32)
        buf = io.BytesIO()
        with wave.open(buf, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes((np.clip(audio, -1, 1) * 32767).astype("<i2").tobytes())
        add(tar, line["id"] + ".wav", buf.getvalue())
        meta = {"rate": RATE, "duration": round(len(audio) / RATE, 3), "words": words}
        add(tar, line["id"] + ".json", json.dumps(meta).encode())
        print("kokoro: %s %.1f s, %d words" % (line["id"], len(audio) / RATE, len(words)), file=sys.stderr)
    tar.close()
    out.close()


if __name__ == "__main__":
    main()
