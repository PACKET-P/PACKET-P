#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Replay ax25sdl's golden traces (packet-net/ax25sdl traces/*.trace.yaml: AX.25 2.2 exchanges with the frames,
primitives, state, sequence variables and timers the spec's prose calls for) against src/pkt/ax25_link through
sdl_driver. `make -C tests sdl-traces` (ref/ax25sdl from tools/fetch-refs.sh). Usage: sdl_traces.py DRIVER TRACE_DIR

Our link is AX.25 2.0, modulo 8: traces that need v2.2 (SABME/modulo 128, XID, SREJ) or a receiver-busy request are
listed as not applicable; the SABME-received ones run as information (a 2.0 station isn't expected to agree).

Mapping policies (the tables model things our link does differently):
- I_frame_pops_off_queue is a tick: our link frames queued data itself, often at once when DL_DATA_request queues it.
  So frames sent at a step whose expectation lists no frame carry forward ("early") to the next step that expects one.
- LM_SEIZE_confirm is our T2 running out (the delayed acknowledgement).
- lm: and internal: effects are not observable here and are skipped; queue/held/replayed are not checked.
- DL-ERROR indications match by family (our link raises one kind)."""
import glob
import os
import subprocess
import sys

import yaml

NOT_APPLICABLE_EVENTS = {"SREJ_received", "XID_received", "DL_FLOW_OFF_request", "DL_FLOW_ON_request",
                         "MDL_NEGOTIATE_request", "TEST_received"}
INFO_EVENTS = {"SABME_received"}
VARS = {"vs": "vs", "vr": "vr", "va": "va", "rc": "rc", "ack_pending": "ack_pending",
        "peer_receiver_busy": "peer_busy", "reject_exception": "reject"}


def classify(t):
    init = t["initial"]
    v = init.get("variables") or {}
    events = {s["inject"]["event"] for s in t["steps"]}
    if init.get("state") == "AwaitingV22Connection":
        return "n/a", "starts in Awaiting V2.2 Connection (v2.2 only)"
    if events & NOT_APPLICABLE_EVENTS:
        return "n/a", "uses " + ", ".join(sorted(events & NOT_APPLICABLE_EVENTS)) + " (not in our 2.0 link)"
    if "SABM_received" in events and not (events - {"SABM_received", "DISC_received", "I_received", "LM_SEIZE_confirm"}):
        return "run", ""
    if v.get("srej_enabled") or v.get("version_2_2"):
        return "n/a", "needs v2.2 / SREJ"
    if v.get("modulo") == 128 and "DL_CONNECT_request" in events:
        return "n/a", "connects at modulo 128 (SABME)"
    if events & INFO_EVENTS:
        return "info", "a v2.2 SABME at a 2.0 station"
    return "run", ""


class Driver:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def cmd(self, line):
        self.p.stdin.write(line + "\n")
        self.p.stdin.flush()
        out = []
        while True:
            r = self.p.stdout.readline()
            if not r:
                raise RuntimeError("driver exited")
            r = r.rstrip("\n")
            if r == "END":
                return out
            out.append(r)

    def close(self):
        self.p.stdin.close()
        self.p.wait()


def parse(lines):
    frames, dls, notes, st = [], [], [], {}
    for r in lines:
        w = r.split()
        if w[0] == "FRAME":
            frames.append({"frame": w[1], "command": w[2] == "1", "pf": w[3] == "1",
                           "nr": None if w[4] == "-" else int(w[4]), "ns": None if w[5] == "-" else int(w[5])})
        elif w[0] == "DL":
            dls.append(w[1])
        elif w[0] == "STATE":
            st["state"] = w[1]
            for kv in w[2:]:
                k, v = kv.split("=")
                st[k] = v
        else:
            notes.append(r)
    return frames, dls, notes, st


def step_command(inj):
    ev = inj["event"]
    if ev == "I_frame_pops_off_queue":
        return "POP"
    if ev == "LM_SEIZE_confirm":
        return "LMSEIZE"
    if ev in ("T1_expiry", "T3_expiry"):
        return ev[:2]
    if ev == "DL_DATA_request":
        return "DL_DATA_request " + str(inj.get("data", "x"))
    if ev.endswith("_received"):
        typ = ev[:-len("_received")]
        role = inj.get("command")
        if role is None:
            role = typ in ("SABM", "SABME", "DISC", "I")
        f = lambda k: "-" if inj.get(k) is None else str(int(inj[k]))
        return "RX %s %d %d %s %s %s" % (typ, 1 if role else 0, 1 if inj.get("pf") else 0, f("nr"), f("ns"),
                                         str(inj.get("data") or "x") if typ == "I" else "-")
    return ev


def frame_ok(want, got):
    if want["frame"] != got["frame"]:
        return False
    for k in ("command", "pf", "nr", "ns"):
        if k in want and want[k] is not None and want[k] != got[k]:
            return False
    return True


def fmt_frame(f):
    s = f["frame"] + ("(cmd" if f["command"] else "(rsp") + (",P/F" if f["pf"] else "")
    if f.get("ns") is not None:
        s += ",ns=%d" % f["ns"]
    if f.get("nr") is not None:
        s += ",nr=%d" % f["nr"]
    return s + ")"


def dl_family(name):
    n = name.upper().replace("-", "_").replace(" ", "_")
    return "DL_ERROR" if n.startswith("DL_ERROR") else n.split("_(")[0]


def run_trace(drv, t):
    init = t["initial"]
    v = init.get("variables") or {}
    tm = init.get("timers") or {}
    drv.cmd("INIT %s %d %d %d %d %d %s %s %d" % (init["state"], v.get("vs", 0), v.get("vr", 0), v.get("va", 0),
                                                 v.get("rc", 0), v.get("k", 4) if v.get("modulo", 8) == 8 else 4,
                                                 tm.get("t1", "stopped"), tm.get("t3", "stopped"),
                                                 1 if v.get("peer_receiver_busy") else 0))
    pending, report, ok = [], [], True
    for i, s in enumerate(t["steps"]):
        name = s.get("name") or s["inject"]["event"]
        exp = s.get("expect") or {}
        frames, dls, notes, st = parse(drv.cmd(step_command(s["inject"])))
        diffs = []
        pending += frames
        if "effects" in exp:
            # a held input the step released (a save) adds its own transition's effects after the step's
            eff = list(exp["effects"]) + [e for r in exp.get("replayed") or [] for e in r.get("effects") or []]
            wf = [e for e in eff if "frame" in e]
            wd = [e["dl"] for e in eff if "dl" in e]
            if wf:
                for w in wf:
                    if pending and frame_ok(w, pending[0]):
                        pending.pop(0)
                    else:
                        diffs.append("frame: want %s, got %s" % (
                            fmt_frame({**{"command": True, "pf": False, "nr": None, "ns": None}, **w}),
                            fmt_frame(pending[0]) if pending else "none"))
                        break
                pass
            elif pending and not frames:
                pass
            if [dl_family(x) for x in wd] != [dl_family(x) for x in dls]:
                diffs.append("primitives: want [%s], got [%s]" % (", ".join(wd), ", ".join(dls)))
        if "state" in exp and exp["state"] != st.get("state"):
            diffs.append("state: want %s, got %s" % (exp["state"], st.get("state")))
        for k, want in (exp.get("variables") or {}).items():
            if k in VARS:
                got = st.get(VARS[k])
                ahead = sum(1 for f in pending if f["frame"] == "I")
                if k == "vs" and got is not None and ahead and (int(got) - int(want)) % 8 == ahead:
                    continue
                if str(int(want) if isinstance(want, bool) else want) != got:
                    diffs.append("%s: want %s, got %s" % (k, int(want) if isinstance(want, bool) else want, got))
        for k, want in (exp.get("timers") or {}).items():
            if k in ("t1", "t3") and st.get(k) != want:
                diffs.append("%s: want %s, got %s" % (k, want, st.get(k)))
        early = frames and "effects" in exp and not [e for e in eff if "frame" in e]
        tag = "ok" if not diffs else "DIFF"
        line = "  %-2d %-58s %s" % (i + 1, name[:58], tag)
        if early:
            line += "  (sent early: %s)" % " ".join(fmt_frame(f) for f in frames)
        report.append(line)
        report += ["       " + d for d in diffs] + ["       " + n for n in notes]
        ok = ok and not diffs
    if pending and t["steps"][-1]["inject"]["event"] == "REJ_received" and all(f["frame"] == "I" for f in pending):
        report.append("     retransmitted after the REJ (the trace asserts the re-queue): " +
                      " ".join(fmt_frame(f) for f in pending))
        pending = []
    if pending:
        report.append("     left unexpected at the end: " + " ".join(fmt_frame(f) for f in pending))
        ok = False
    return ok, report


def main():
    drv_path, trace_dir = sys.argv[1], sys.argv[2]
    files = sorted(glob.glob(os.path.join(trace_dir, "*.trace.yaml")))
    if not files:
        print("sdl_traces: no traces in %s (tools/fetch-refs.sh ax25sdl)" % trace_dir)
        return 2
    traces = [yaml.safe_load(open(f)) for f in files]
    drv = Driver(drv_path)
    counts = {"pass": 0, "fail": 0, "n/a": 0, "info": 0}
    for t in traces:
        kind, why = classify(t)
        xf = "  [ax25sdl xfail: %s]" % t["expected_failure"] if t.get("expected_failure") else ""
        if kind == "n/a":
            print("N/A   %s: %s" % (t["scenario"], why))
            counts["n/a"] += 1
            continue
        ok, rep = run_trace(drv, t)
        if kind == "info":
            print("INFO  %s (%s)%s" % (t["scenario"], why, xf))
            counts["info"] += 1
        else:
            print("%s  %s%s" % ("PASS" if ok else "FAIL", t["scenario"], xf))
            counts["pass" if ok else "fail"] += 1
        if not ok or kind == "info":
            print("\n".join(rep))
    drv.close()
    print("\n%d pass, %d fail, %d not applicable, %d information" % (counts["pass"], counts["fail"], counts["n/a"],
                                                                     counts["info"]))
    return 1 if counts["fail"] else 0


if __name__ == "__main__":
    sys.exit(main())
