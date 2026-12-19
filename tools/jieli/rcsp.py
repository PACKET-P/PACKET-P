# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""rcsp.py MAC: JieLi RCSP on the module's BLE ae00 service (write ae01, notify ae02): authenticate, then read-only
queries GET_TARGET_FEATURE_MAP (2), GET_TARGET_INFO (3) and GET_DEV_MD5 (0xD4). Nothing else: frame() refuses any
other opcode, the OTA ones (0xE1-0xE8) above all: 0xE2 starts the loader download on a single-bank module."""
import os, subprocess, sys, threading, queue, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from e1 import jl_auth_reply

ALLOWED = {2, 3, 0xD4}	# feature map, target info, firmware MD5: read-only
# BLEI: a BLE bridge speaking blei's line protocol (docs/BLUETOOTH-RESEARCH.md: "N <char> <hex>" out, "W <char> <hex>" in)
BLEI = os.environ.get("BLEI", "/mnt/c/Users/Public/blescan/blei.exe")
p = subprocess.Popen([BLEI, sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                     text=True, bufsize=1)
q = queue.Queue()
threading.Thread(target=lambda: [q.put(l.strip()) for l in p.stdout], daemon=True).start()
t0 = time.time()


def log(s):
    print("%6.2f %s" % (time.time() - t0, s), flush=True)


def wait(pred, timeout):
    end = time.time() + timeout
    while time.time() < end:
        try:
            l = q.get(timeout=max(0.01, end - time.time()))
        except queue.Empty:
            break
        log("<< " + l)
        if pred(l):
            return l
    return None


def write(hexs):
    log(">> ae01 " + hexs)
    p.stdin.write("W ae01 %s\n" % hexs)


def note(l):
    return l.startswith("N ae02 ")


def frame(op, sn, params):
    assert op in ALLOWED
    body = bytes([sn]) + params
    return b"\xfe\xdc\xba\xc0" + bytes([op]) + len(body).to_bytes(2, "big") + body + b"\xef"


try:
    if not wait(lambda l: l.startswith("R"), 30):
        raise SystemExit("no connection")
    # 1. our challenge
    rand = b"\x00" + os.urandom(16)
    write(rand.hex())
    l = wait(note, 5)
    want = jl_auth_reply(rand)
    got = bytes.fromhex(l.split()[2]) if l else b""
    log("expected %s, %s" % (want.hex(), "MATCH" if got == want else "no match"))
    if got != want:
        raise SystemExit("auth: the module's answer isn't our E1 (or it didn't answer)")
    write(b"\x02pass".hex())
    # 2. its challenge
    l = wait(lambda l: note(l) and l.split()[2].startswith("00") and len(l.split()[2]) == 34, 5)
    if l:
        write(jl_auth_reply(bytes.fromhex(l.split()[2])).hex())
        wait(lambda l: note(l) and l.split()[2] == b"\x02pass".hex(), 5)
    # 3. queries
    write(frame(2, 1, b"").hex())
    wait(lambda l: False, 3)
    write(frame(3, 2, b"\xff\xff\xff\xff\x00").hex())
    wait(lambda l: False, 4)
    write(frame(0xD4, 3, b"").hex())
    wait(lambda l: False, 4)
finally:
    try:
        p.stdin.write("Q\n"); p.stdin.flush()
    except Exception:
        pass
    p.wait(timeout=10)
