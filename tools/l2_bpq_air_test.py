#!/usr/bin/env python3
"""On air: the DM-32's own AX.25 link (connected mode) against LinBPQ, with the MMDVM_HS hat as LinBPQ's KISS TNC.

LinBPQ runs on the build VM (its binary needs a newer glibc than this machine has): this script bridges the hat's
KISS serial port to a local TCP port and opens an SSH tunnel so LinBPQ's KISS TCP client on the VM reaches it (and
LinBPQ's telnet console reaches this script). Both stations use the operator's callsign: LinBPQ's node is CALL-10,
the radio's link CALL with the Packet settings' SSID. Nothing is sent unless the radio's channel is on the hat's
frequency. Checks:
  1. the radio connects to the node, gets its CTEXT, runs INFO and NODES, then BYE (the node disconnects it)
  2. a longer answer (?, several I frames)
  3. the node (its telnet console) connects to the radio; text each way; the radio disconnects
Everything is put back: the channel's mode, incoming links off, the hat's mode.
  tools/l2_bpq_air_test.py [--call 2E0SIP] [--mode 3]"""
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
sys.path.insert(0, str(ROOT.parent / "HS-packet/tools"))
import rfoundry_debug as R  # noqa: E402
import hsctl  # noqa: E402
import serial  # noqa: E402

VM = ROOT.parent / "research/vm"
HOST = [line.split("=", 1)[1].strip() for line in open(VM / "state.env") if line.startswith("HOST=")][0]
SSH = ["ssh", "-i", str(VM / "key"), "-o", f"UserKnownHostsFile={VM / 'kh'}", "-o", "BatchMode=yes", f"root@{HOST}"]
LINBPQ = "/root/node/linbpq/linbpq"
results = []

BPQ_CFG = """SIMPLE
NODECALL={call}-10
NODEALIAS=TEST
LOCATOR=NONE
IDINTERVAL=0
BTINTERVAL=0
NODESINTERVAL=0
CTEXT:
Welcome to the {call}-10 test node
***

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
 TXDELAY=30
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


class Bridge(threading.Thread):
    """The hat's KISS serial port as a TCP server (one client: LinBPQ through the tunnel)"""

    def __init__(self, dev, port):
        super().__init__(daemon=True)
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
    subprocess.run(SSH + [f"pkill -x linbpq; rm -rf /tmp/bpqair && mkdir /tmp/bpqair && cat > /tmp/bpqair/bpq32.cfg && "
                          f"cd /tmp/bpqair && (nohup {LINBPQ} >/dev/null 2>&1 &)"], input=cfg, text=True, check=True)

    def l2():
        kv = d.view(["aprs"])
        return kv.get("pkt.l2_state"), kv.get("pkt.l2_peer")

    def wait_state(want, t):
        end = time.time() + t
        while time.time() < end:
            if l2()[0] == want:
                return True
            time.sleep(0.3)
        return False

    def read_text(t):
        out = b""
        end = time.time() + t
        while time.time() < end:
            out += d.l2_read()
            time.sleep(0.3)
        return out.decode("latin-1")

    def read_until(text, t):
        out = ""
        end = time.time() + t
        while time.time() < end and text not in out:
            out += d.l2_read().decode("latin-1")
            time.sleep(0.3)
        return out

    node = f"{a.call.upper()}-10"
    try:
        end = time.time() + 30
        while bridge.client is None and time.time() < end:
            time.sleep(0.3)
        check(bridge.client is not None, "LinBPQ (VM) reached the hat's KISS port through the tunnel")
        time.sleep(3)
        d.aprs_set("kiss", 0)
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
        own = d.view(["aprs"]).get("pkt.l2_me")
        tn.send(f"C 1 {own}")
        check(wait_state("connected", 40), f"the node connects to the radio ({own}): incoming")
        check(tn.expect(f"Connected to {own}", 30), "the node says it is connected")
        d.l2_send("hello from the DM-32\r")
        check(tn.expect("hello from the DM-32", 30), "the radio's text reaches the node's console")
        for i in range(int(os.environ.get("BACK_REPEAT", "1"))):
            t0 = time.time()
            tn.send(f"and back from LinBPQ {i}")
            t = read_until(f"and back from LinBPQ {i}", 45)
            v = d.view(["aprs"])
            print(f"  back {i}: {time.time() - t0:.1f} s, I in {v.get('pkt.l2_i_in')}, retries {v.get('pkt.l2_retries')}, "
                  f"state {v.get('pkt.l2_state')}", flush=True)
            check(f"and back from LinBPQ {i}" in t, f"the node's text reaches the radio ({t.strip()[:60]!r})")
        d.l2_disconnect()
        check(wait_state("disconnected", 30), "the radio disconnects")
        check(tn.expect(r"(?i)disconnected|returned to node", 30), "the node sees it")
        v = d.view(["aprs"])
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
