#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""The packet modes each radio's PACKET/P build carries, for the release manifest (tools/package-release.py) and the web
site's per-radio mode table (packetp-site tools/snapshot.py).
    tools/packet_modes.py [--board dm32|dm36|mduv380|dm1701] [--json]
A mode is carried when the board's build has every switch it needs (tools/build-image.sh --print-config for that
board: CONFIG_PKT_FAST=n leaves out the 9600-baud modes, CONFIG_PKT_NON_AFSK=n all but AFSK 1200, src/pkt/pkt_mode.c). How the radio sends it and how far it has
been tested are the radio's own facts, from the bench (README.md "Modes", docs/RT3S-PORT-PLAN.md).
Output (--json): {"board": ID, "modes": [{"nino", "short", "name", "carried", "tx", "status", "note"}, ...]} in
NinoTNC's order; otherwise a table.
"""
import argparse
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# NinoTNC's numbers, the radio's short names, NinoTNC's names, and the build switches a mode needs (CONFIG_*=y)
MODES = [
	(0, "9600G", "GFSK 9600, AX.25 (G3RUH)", ["PKT_FAST", "PKT_NON_AFSK"]),
	(1, "19200CI", "C4FSK 19200, IL2Pc", ["PKT_FAST", "PKT_NON_AFSK"]),
	(2, "9600GI", "GFSK 9600, IL2Pc", ["PKT_FAST", "PKT_NON_AFSK"]),
	(3, "9600CI", "C4FSK 9600, IL2Pc", ["PKT_NON_AFSK"]),
	(4, "4800GI", "GFSK 4800, IL2Pc", ["PKT_NON_AFSK"]),
	(5, "3600QI", "QPSK 3600, IL2Pc", ["PKT_NON_AFSK"]),
	(6, "1200A", "AFSK 1200, AX.25", []),
	(7, "1200AI", "AFSK 1200, IL2Pc", []),
]

# Per radio: how each carried mode is sent, its test status, and a note; and why the others aren't carried
RADIOS = {
	"dm32": {
		"tx": {"9600G": "software modulator", "19200CI": "software modulator", "9600GI": "software modulator",
		       "9600CI": "software modulator", "4800GI": "software modulator", "3600QI": "software modulator",
		       "1200A": "software modulator", "1200AI": "software modulator"},
		"status": {},
		"note": {"9600G": "25 kHz channel", "19200CI": "25 kHz channel; half deviation on 2 m",
			 "9600GI": "25 kHz channel", "9600CI": "25 kHz channel", "3600QI": "flat or microphone audio"},
		"absent": "",
	},
	"dm36": {
		"tx": {"9600G": "software modulator", "19200CI": "software modulator", "9600GI": "software modulator",
		       "9600CI": "software modulator", "4800GI": "software modulator", "3600QI": "software modulator",
		       "1200A": "software modulator", "1200AI": "software modulator"},
		"status": {},
		"note": {"9600G": "25 kHz channel", "19200CI": "25 kHz channel; half deviation on 2 m", "9600GI": "25 kHz channel",
			 "9600CI": "25 kHz channel", "3600QI": "flat or microphone audio"},
		"absent": "",
	},
	"mduv380": {
		"tx": {"9600CI": "software modulator", "4800GI": "software modulator", "3600QI": "FM audio (PWM)",
		       "1200A": "tone generator", "1200AI": "tone generator"},
		"status": {},
		"note": {"9600CI": "25 kHz channel", "3600QI": "receive misses about 1 frame in 10"},
		"absent": "the radio's receive audio stops at about 3.4 kHz",
	},
	"dm1701": {
		"tx": {"1200A": "tone generator", "1200AI": "tone generator"},
		"status": {"1200A": "not tested on this radio", "1200AI": "not tested on this radio"},
		"note": {},
		"absent": "not tried on this radio",
	},
}


def config(board):
	"""The board's build switches, as tools/build-image.sh gives them"""
	out = subprocess.run(["sh", os.path.join(ROOT, "tools", "build-image.sh"), "BOARD=" + board, "--print-config"],
			     capture_output=True, text=True, check=True).stdout.split()
	return {k[len("CONFIG_"):]: v for k, v in (w.split("=", 1) for w in out if w.startswith("CONFIG_") and "=" in w)}


def modes(board):
	if board not in RADIOS:
		raise SystemExit("packet_modes: no radio data for %s (RADIOS)" % board)
	cfg, r = config(board), RADIOS[board]
	out = []
	for nino, short, name, needs in MODES:
		# a switch the board's line doesn't name is the build's default: on for these (config/features.mk)
		carried = all(cfg.get(n, "y") == "y" for n in needs)
		out.append({"nino": nino, "short": short, "name": name, "carried": carried,
			    "tx": r["tx"].get(short, "") if carried else "",
			    "status": (r["status"].get(short, "bench tested") if carried else "not carried"),
			    "note": r["note"].get(short, "") if carried else r["absent"]})
	return out


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("--board", default="dm32")
	ap.add_argument("--json", action="store_true")
	a = ap.parse_args()
	m = modes(a.board)
	if a.json:
		json.dump({"board": a.board, "modes": m}, sys.stdout, indent=1)
		print()
		return 0
	for x in m:
		print("%d %-8s %-26s %-3s %-20s %-16s %s" % (x["nino"], x["short"], x["name"], "yes" if x["carried"] else "no",
							    x["tx"], x["status"], x["note"]))
	return 0


if __name__ == "__main__":
	sys.exit(main())
