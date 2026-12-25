#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""On air: the DM-32's own AX.25 link (connected mode) against LinBPQ, with the MMDVM_HS hat as LinBPQ's KISS TNC.

LinBPQ runs on another machine over ssh, BPQ_HOST (a host name ssh knows, as in ~/.ssh/config), from BPQ_LINBPQ there
(default linbpq on PATH; ci/build-tools.sh builds one): this script bridges the hat's KISS serial port to a local TCP
port and opens an SSH tunnel so LinBPQ's KISS TCP client there reaches it (and LinBPQ's telnet console reaches this
script). Both stations use the operator's callsign: LinBPQ's node is CALL-10,
the radio's link CALL with the Packet settings' SSID. Nothing is sent unless the radio's channel is on the hat's
frequency. Checks:
  1. the radio connects to the node, gets its CTEXT, runs INFO and NODES, then BYE (the node disconnects it)
  2. a longer answer (?, several I frames)
  3. the node (its telnet console) connects to the radio; text each way; the radio disconnects
Part 5 drives the radio's own Packet screens by its keys (SHOT_DIR=dir saves screenshots of them).
Everything is put back: the channel's mode, incoming links off, the hat's mode.
  BPQ_HOST=build-box tools/l2_bpq_air_test.py [--call 2E0SIP] [--mode 3]"""
import argparse
import os
import re
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "build/rf/tools"))
sys.path.insert(0, str(ROOT.parent / "PACKET-HS-7021/tools"))
import rfoundry_debug as R  # noqa: E402
import hsctl  # noqa: E402
import serial  # noqa: E402

if not os.environ.get("BPQ_HOST"):
    sys.exit("l2_bpq_air_test: set BPQ_HOST to the machine LinBPQ runs on (an ssh host name)")
SSH = ["ssh", "-o", "BatchMode=yes", os.environ["BPQ_HOST"]]
LINBPQ = os.environ.get("BPQ_LINBPQ", "linbpq")
results = []

BPQ_CFG = """SIMPLE
NODECALL={call}-10
NODEALIAS=TEST
LOCATOR=NONE
IDINTERVAL=0
BTINTERVAL=0
NODESINTERVAL=0
LINMAIL
CTEXT:
Welcome to the {call}-10 test node
***
APPLICATION 1,BBS,,{call}-1,TSTBBS,255

PORT
 PORTNUM=1
 ID=KISS-TCP to the MMDVM_HS hat
 TYPE=ASYNC
 PROTOCOL=KISS
 IPADDR=127.0.0.1
 TCPPORT=8100
 CHANNEL=A
 QUALITY=0
 MAXFRAME=4
 FRACK=5000
 RESPTIME=1500
 RETRIES=8
 PACLEN=128
 TXDELAY=300
 SLOTTIME=10
 PERSIST=63
ENDPORT

PORT
 PORTNUM=2
 ID=Telnet
 DRIVER=TELNET
 CONFIG
  TCPPORT=8010
  LOGINPROMPT=user:
  PASSWORDPROMPT=password:
  MAXSESSIONS=2
  USER=test,test,{call}-11,,SYSOP
ENDPORT
"""


def check(ok, what):
    results.append(bool(ok))
    print(("ok   " if ok else "FAIL ") + what, flush=True)


def describe(f):
    """A KISS data frame's AX.25 header in brief: SRC>DST control"""
    if len(f) < 15:
        return f.hex()
    def call(o):
        c = "".join(chr(b >> 1) for b in f[o:o + 6]).strip()
        ssid = (f[o + 6] >> 1) & 15
        return c + (f"-{ssid}" if ssid else "")
    al = 14
    while al < len(f) and not (f[al - 1] & 1):
        al += 7
    c = f[al] if al < len(f) else 0
    cr = "C" if f[6] & 0x80 else "R"
    pf = (c >> 4) & 1
    if not c & 1:
        t = f"I ns={(c >> 1) & 7} nr={c >> 5} p={pf} len={len(f) - al - 2}"
    elif c & 3 == 1:
        t = {0: "RR", 4: "RNR", 8: "REJ"}.get(c & 0x0C, "S?") + f" nr={c >> 5} pf={pf}"
    else:
        t = {0x2F: "SABM", 0x43: "DISC", 0x63: "UA", 0x0F: "DM", 0x03: "UI", 0x87: "FRMR"}.get(c & 0xEF, f"U{c:02x}") + f" pf={pf}"
    return f"{call(7)}>{call(0)} {cr} {t}"


class FrameLog:
    """KISS frames passing through the bridge, decoded, with times (BRIDGE_LOG)"""

    def __init__(self, path):
        self.f = open(path, "w") if path else None
        self.t0 = time.time()
        self.buf = {"to_hat": bytearray(), "from_hat": bytearray()}

    def feed(self, way, data):
        if not self.f:
            return
        b = self.buf[way]
        for x in data:
            if x == 0xC0:
                if len(b) > 1 and b[0] == 0x00:
                    raw = bytes(b[1:]).replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb")
                    who = "BPQ -> hat (to send)" if way == "to_hat" else "hat heard"
                    self.f.write(f"{time.time() - self.t0:8.2f} {who:22} {describe(raw)}\n")
                    self.f.flush()
                b.clear()
            else:
                b.append(x)


class Bridge(threading.Thread):
    """The hat's KISS serial port as a TCP server (one client: LinBPQ through the tunnel)"""

    def __init__(self, dev, port):
        super().__init__(daemon=True)
        self.log = FrameLog(os.environ.get("BRIDGE_LOG"))
        self.ser = serial.Serial(dev, 57600, timeout=0.02)
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", port))
        self.srv.listen(1)
        self.client = None
        self.stop = False

    def run(self):
        self.srv.settimeout(0.2)
        while not self.stop:
            if self.client is None:
                try:
                    self.client, _ = self.srv.accept()
                    self.client.settimeout(0.01)
                except socket.timeout:
                    continue
            d = self.ser.read(4096)
            if d:
                self.log.feed("from_hat", d)
                try:
                    self.client.sendall(d)
                except OSError:
                    self.client = None
                    continue
            try:
                d = self.client.recv(4096)
                if d == b"":
                    self.client = None
                elif d:
                    self.log.feed("to_hat", d)
                    self.ser.write(d)
            except socket.timeout:
                pass
            except OSError:
                self.client = None


class Telnet:
    def __init__(self, port=8010):
        for _ in range(100):
            try:
                self.s = socket.create_connection(("127.0.0.1", port))
                break
            except OSError:
                time.sleep(0.3)
        self.s.settimeout(0.2)
        self.buf = ""

    def send(self, line):
        self.s.sendall(line.encode() + b"\r\n")

    def expect(self, pattern, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            m = re.search(pattern, self.buf, re.S)
            if m:
                self.buf = self.buf[m.end():]
                return True
            try:
                d = self.s.recv(4096)
                if d:
                    self.buf += d.decode("latin-1")
            except socket.timeout:
                pass
        return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--call", default="2E0SIP", help="the operator's callsign (the radio's, without SSID)")
    ap.add_argument("--mode", type=int, default=3, help="the packet mode (3 C4FSK 9600, 4 GFSK 4800)")
    ap.add_argument("--radio", default="/dev/ttyUSB0")
    ap.add_argument("--hat", default="/dev/ttyACM0")
    a = ap.parse_args()
    d = R.DebugLink(a.radio)
    k = hsctl.Kiss(a.hat)
    k.drain(0.3)
    show = dict(x.split("=", 1) for x in (k.cfg("SHOW") or "").split() if "=" in x)
    rx = int(d.view().get("rx_hz", 0))
    if int(show.get("freq", 0)) == 0 or rx != int(show["freq"]):
        print(f"refused: the radio is on {rx} Hz, the hat on {show.get('freq')} Hz")
        return 2
    hat_mode = int(show.get("mode", 3))
    k.send(0x06, bytes([16 + a.mode]))	# the hat in the test's mode until reset
    time.sleep(0.5)
    k.close()

    bridge = Bridge(a.hat, 8100)
    bridge.start()
    tunnel = subprocess.Popen(SSH[:-1] + ["-N", "-o", "ExitOnForwardFailure=yes", "-R", "8100:127.0.0.1:8100",
                                          "-L", "8010:127.0.0.1:8010", SSH[-1]])
    time.sleep(2)
    cfg = BPQ_CFG.format(call=a.call.upper())
    # Its BBS (part 6): tests/bpq/mail's settings, with our call (a new user's messages not held for the sysop)
    mail_cfg = (ROOT / "tests/bpq/mail/linmail.cfg").read_text().replace("M0BPQ", a.call.upper())
    subprocess.run(SSH + ["pkill -x linbpq; rm -rf /tmp/bpqair && mkdir /tmp/bpqair && cat > /tmp/bpqair/linmail.cfg"],
                   input=mail_cfg, text=True, check=True)
    subprocess.run(SSH + [f"cat > /tmp/bpqair/bpq32.cfg && cd /tmp/bpqair && (nohup {LINBPQ} mail >/dev/null 2>&1 &)"],
                   input=cfg, text=True, check=True)

    def l2():
        kv = d.view(["aprs", "pkt"])
        return kv.get("pkt.l2_state"), kv.get("pkt.l2_peer")

    radio_log = open(os.environ["RADIO_LOG"], "w") if os.environ.get("RADIO_LOG") else None
    t_start = bridge.log.t0

    def mon_poll():
        if radio_log:
            for line in d.mon_read().splitlines():
                if line.strip():
                    radio_log.write(f"{time.time() - t_start:8.2f} radio heard {line}\n")
            radio_log.flush()

    if radio_log:
        d.mon(True)

    def wait_state(want, t):
        end = time.time() + t
        while time.time() < end:
            mon_poll()
            if l2()[0] == want:
                return True
            time.sleep(0.3)
        return False

    def read_text(t):
        out = b""
        end = time.time() + t
        while time.time() < end:
            out += d.l2_read()
            mon_poll()
            time.sleep(0.3)
        return out.decode("latin-1")

    def read_until(text, t):
        out = ""
        end = time.time() + t
        while time.time() < end and text not in out:
            out += d.l2_read().decode("latin-1")
            mon_poll()
            time.sleep(0.3)
        return out

    node = f"{a.call.upper()}-10"
    try:
        end = time.time() + 30
        while bridge.client is None and time.time() < end:
            time.sleep(0.3)
        check(bridge.client is not None, "LinBPQ reached the hat's KISS port through the tunnel")
        time.sleep(3)
        d.aprs_set("kiss", 0)
        d.aprs_set("pkt_term", 1)	# USB serial: Terminal (Ctrl-C opens the terminal there only, patch 0117)
        d.dmr_fields(mode="packet", cc=a.mode)
        time.sleep(2)
        d.l2_read()	# anything old
        # 1
        d.l2_connect(node)
        check(wait_state("connected", 40), f"the radio connects to {node}")
        t = read_text(6)
        check(f"Welcome to the {node} test node" in t, f"CTEXT ({t.strip()[:70]!r})")
        d.l2_send("INFO\r")
        t = read_until("}", 25)
        check("}" in t, f"INFO answered: the node's prompt came back ({t.strip()[:70]!r})")
        # 2
        d.l2_send("?\r")
        t = read_text(10)
        check(len(t) > 20, f"? answered ({len(t)} bytes: {t.strip()[:60]!r})")
        d.l2_send("BYE\r")
        check(wait_state("disconnected", 30), "BYE: the node disconnects the radio")
        t = read_text(1)
        check("DISCONNECTED" in t, "the radio reports it")
        # 3
        d.l2_accept(True)
        tn = Telnet()
        check(tn.expect("user:", 15), "the node's telnet console")
        tn.send("test")
        tn.expect("password:", 5)
        tn.send("test")
        tn.expect(r"\}|Connected", 10)
        own = d.view(["aprs", "pkt"]).get("pkt.l2_me")
        tn.send(f"C 1 {own}")
        check(wait_state("connected", 40), f"the node connects to the radio ({own}): incoming")
        check(tn.expect(f"Connected to {own}", 30), "the node says it is connected")
        d.l2_send("hello from the DM-32\r")
        check(tn.expect("hello from the DM-32", 30), "the radio's text reaches the node's console")
        for i in range(int(os.environ.get("BACK_REPEAT", "1"))):
            time.sleep(float(os.environ.get("BACK_PAUSE", "0")))
            t0 = time.time()
            tn.send(f"and back from LinBPQ {i}")
            t = read_until(f"and back from LinBPQ {i}", 45)
            v = d.view()
            keys = ("aprs.rx_frames", "aprs.rf_sent", "aprs.rf_busy", "pkt.rx_opens", "pkt.rx_fails", "pkt.rx_gap_last",
                    "pkt.rx_gap_max", "pkt.dec_syncs", "pkt.dec_bad_headers", "pkt.dec_frames", "pkt.dec_bad_frames",
                    "pkt.dec_fixed")
            print(f"  back {i}: {time.time() - t0:.1f} s, I in {v.get('pkt.l2_i_in')}, retries {v.get('pkt.l2_retries')}, "
                  + " ".join(f"{k.split('.')[1]}={v.get(k)}" for k in keys), flush=True)
            check(f"and back from LinBPQ {i}" in t, f"the node's text reaches the radio ({t.strip()[:60]!r})")
        d.l2_disconnect()
        check(wait_state("disconnected", 30), "the radio disconnects")
        check(tn.expect(r"(?i)disconnected|returned to node", 30), "the node sees it")
        v = d.view(["aprs", "pkt"])
        print(f"  radio link counters: I in {v.get('pkt.l2_i_in')}, I out {v.get('pkt.l2_i_out')}, "
              f"retries {v.get('pkt.l2_retries')}")
        # 4: the serial terminal (TNC2-like) on the radio's own serial port, as a user at a terminal
        d.l2_accept(False)
        time.sleep(1)
        ser = d.s

        def term(text, wait_for, t=20):
            ser.write(text.encode("latin-1"))
            ser.flush()
            got = ""
            end = time.time() + t
            while time.time() < end:
                got += ser.read(4096).decode("latin-1", "replace")
                if wait_for in got:
                    return got
            return got

        out = term("\x03", "cmd:", 5)
        check("cmd:" in out, "terminal: Ctrl-C gives the prompt")
        out = term("display\r", "Link:", 5)
        check("MYCALL" in out and "Link: disconnected" in out, "terminal: DISPLAY")
        out = term(f"c {node}\r", "Welcome to the", 40)
        check(f"*** CONNECTED to {node}" in out and f"Welcome to the {node} test node" in out,
              "terminal: C connects, the node's CTEXT shown")
        out = term("INFO\r", "}", 25)
        check("}" in out, "terminal: converse mode, INFO answered")
        out = term("\x03", "cmd:", 5)
        check("cmd:" in out, "terminal: Ctrl-C back to the prompt while connected")
        out = term("d\r", "DISCONNECTED", 30)
        check("DISCONNECTED" in out, "terminal: D disconnects")
        out = term("quit\r", "Bye", 5)
        check("Bye" in out, "terminal: QUIT")
        time.sleep(1)
        # 5: the radio's own screens (Tools > Packet > Terminal), by its keys over the debug link: the station typed on
        # the keypad, connect, a line typed and sent, # disconnects. SHOT_DIR: screenshots of the real screen there
        shots = os.environ.get("SHOT_DIR")

        def shot(name):
            if shots:
                info, data, _ = d.screenshot()
                w, h, rows = R.to_rgb(info, data, False)
                R.write_png(os.path.join(shots, name + ".png"), w, h, rows, 2)

        def screen():
            return d.view(["link"]).get("ui.screen")

        def keys(*names, pause=0.25):
            for n in names:
                d.key(n)
                time.sleep(pause)

        def type_text(text):
            sets = {"0": " 0", "1": ".-/", "2": "ABC", "3": "DEF", "4": "GHI", "5": "JKL", "6": "MNO", "7": "PQRS",
                    "8": "TUV", "9": "WXYZ"}
            for ch in text.upper():
                if ch.isdigit():
                    d.key(ch, R.LONG)	# a held digit types the digit
                else:
                    key = next(k for k, v in sets.items() if ch in v)
                    for _ in range(sets[key].index(ch) + 1):
                        d.key(key)
                        time.sleep(0.08)
                time.sleep(1.2)		# past the multi-tap window: the next press starts a new character
        keys(*["back"] * 6)
        d.dmr_fields(mode="packet", cc=a.mode)	# Back at Home drops the channel's temporary changes: again
        time.sleep(2)
        keys("ok", "6", "9", "ok")
        check(screen() == "packet-terminal", f"screens: Tools > Packet > Terminal ({screen()})")
        keys("ok")
        check(screen() == "aprs-to", f"screens: OK asks for the station ({screen()})")
        keys(*["left"] * 20, pause=0.05)	# the last station offered: cleared
        type_text(node)
        shot("p5_radio_callsign")
        d.l2_read()
        keys("ok")
        check(wait_state("connected", 40), f"screens: the typed station {node} connected")
        t = read_text(6)
        check(f"Welcome to the {node} test node" in t, "screens: the node's CTEXT")
        keys("ok")
        check(screen() == "message-text", f"screens: OK types a line ({screen()})")
        type_text("I")
        keys("ok")
        t = read_until("}", 25)
        check("> I\r" in t and "}" in t, f"screens: the line sent (echoed) and INFO answered ({t.strip()[:50]!r})")
        check(screen() == "packet-terminal", "screens: back on the terminal")
        time.sleep(1)
        shot("p5_radio_terminal")
        keys("hash")
        check(wait_state("disconnected", 30), "screens: # disconnects")
        time.sleep(1)
        shot("p5_radio_terminal_disconnected")
        keys("back", "down", "ok")
        check(screen() == "packet-monitor", f"screens: Monitor ({screen()})")
        time.sleep(1)
        shot("p5_radio_monitor")
        keys(*["back"] * 4)
        # 6: Mail (the radio's BPQ-style client, by its keys) with the node's BBS {call}-1: the Mail BBS set, Mail
        # opened (logged in, listed), a message written to ourselves, Check for mail, read it, # # deletes it, leave
        bbs = f"{a.call.upper()}-1"
        keys(*["back"] * 4)
        d.dmr_fields(mode="packet", cc=a.mode)
        time.sleep(2)
        keys("ok", "6", "9", "up", "ok")	# Packet's last row: Mail BBS
        check(screen() == "aprs-to", f"mail: Mail BBS asks for the call ({screen()})")
        keys(*["left"] * 14, pause=0.05)
        type_text(bbs)
        keys("ok")
        check(d.view(["aprs_set"]).get("set.pkt_bbs") == bbs, f"mail: Mail BBS set ({bbs})")
        d.l2_read()
        keys("3")
        check(screen() == "packet-mail", f"mail: Mail ({screen()})")
        keys("ok")				# Connect through: Direct
        t = read_until("de ", 60)
        t += read_until(">", 20)
        t += read_until(f"de {a.call.upper()}>", 40)	# the list's prompt
        check(wait_state("connected", 1) and "BPQ" in t, f"mail: connected to {bbs}, logged in ({t.strip()[:60]!r})")
        time.sleep(1)
        shot("p6_radio_mail")
        keys("ok")				# New message
        check(screen() == "aprs-to", f"mail: To ({screen()})")
        type_text(a.call)
        keys("ok")
        check(screen() == "message-text", f"mail: the subject ({screen()})")
        type_text("HI")
        keys("ok")
        type_text("TEST")
        keys("ok")
        t = read_until("Message: ", 60)
        t += read_until(">", 20)
        check(re.search(r"Message: \d+", t) is not None, f"mail: sent ({t.strip()[-60:]!r})")
        keys("down", "ok")			# Check for mail
        t = read_until(f"de {a.call.upper()}>", 60)
        m = re.search(r"(\d+)\s+\d\d-\w{3} P\w\s+\d+ " + a.call.upper() + r".* HI", t)
        check(m is not None, f"mail: listed ({t.strip()[:70]!r})")
        time.sleep(1)
        shot("p6_radio_mail_listed")
        keys("down", "ok")			# the newest: ours
        check(screen() == "packet-mail-read", f"mail: read ({screen()})")
        t = read_until("[End of Message", 60)
        t += read_until(">", 20)
        check("Title: HI" in t and "TEST" in t, f"mail: its text ({t.strip()[:60]!r})")
        time.sleep(1)
        shot("p6_radio_mail_read")
        keys("hash", "hash")
        t = read_until("Killed", 40)
        check("Killed" in t, f"mail: # # deletes it ({t.strip()[:40]!r})")
        check(screen() == "packet-mail", "mail: back to the list")
        time.sleep(2)
        shot("p6_radio_mail_deleted")
        keys(*["back"] * 3)
        check(wait_state("disconnected", 30), "mail: left: B, the link closed")
    finally:
        try:
            d.l2_accept(False)
            d.l2_disconnect()
            d.clear_temporary()
        except R.DebugLinkError:
            pass
        subprocess.run(SSH + [f"pkill -x linbpq; rm -rf /tmp/bpqair"])
        tunnel.terminate()
        bridge.stop = True
        bridge.join(2)
        bridge.ser.close()
        k = hsctl.Kiss(a.hat)
        k.send(0x06, bytes([16 + hat_mode]))
        k.drain(0.5)
        print("restored")
    print(f"{'PASS' if all(results) else 'FAIL'}: {sum(results)}/{len(results)}")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
