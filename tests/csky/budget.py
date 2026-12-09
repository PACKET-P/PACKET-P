#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""The receivers' CPU budget: tests/csky/run.sh and run_qpsk.sh's instructions per input sample against
tests/csky/budget.txt, failing a mode more than 20 % over its budget (docs/RELEASE-AND-TEST-PLAN.md tier 2: CPU
regressions show before the radio drops frames).

  sh tests/csky/run.sh > cpu.txt; sh tests/csky/run_qpsk.sh >> cpu.txt
  python3 tests/csky/budget.py cpu.txt              check
  python3 tests/csky/budget.py --update cpu.txt     write the measured counts as the new budget (after a deliberate
                                                    change: commit budget.txt with it)
"""
import os
import re
import sys

BUDGET = os.path.join(os.path.dirname(os.path.abspath(__file__)), "budget.txt")
MARGIN = 1.20


def measure(text):
    """{(signal, mode): instructions an input sample} from the scripts' output"""
    out = {}
    for line in text.splitlines():
        # run.sh: "noise:  9600GI   41.2, 9600G   39.0, ... instructions an input sample"
        m = re.match(r"(noise|bursts):\s+(.*)\s+instructions an input sample", line)
        if m:
            for part in m.group(2).split(","):
                name, value = part.strip().rsplit(None, 1)
                out[(m.group(1), name)] = float(value)
        # run_qpsk.sh: "QPSK bursts:   52.3 instructions an 8 kHz sample: ..."
        m = re.match(r"(noise|QPSK bursts):\s+([0-9.]+) instructions an 8 kHz sample", line)
        if m:
            out[("bursts" if m.group(1) == "QPSK bursts" else "noise", "3600QI")] = float(m.group(2))
    return out


def load():
    budget = {}
    with open(BUDGET) as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if line:
                sig, value, name = line.split(None, 2)
                budget[(sig, name)] = float(value)
    return budget


def main(argv):
    update = argv[:1] == ["--update"]
    files = argv[1:] if update else argv
    if not files:
        print(__doc__, file=sys.stderr)
        return 2
    got = {}
    for fn in files:
        with open(fn) as f:
            got.update(measure(f.read()))
    if not got:
        print("budget: no counts in %s" % ", ".join(files), file=sys.stderr)
        return 1
    if update:
        with open(BUDGET, "w") as f:
            f.write("# SPDX-License-Identifier: MIT\n# Copyright (c) 2026 The PACKET/P Authors\n"
                    "# Instructions an input sample on the CK803 (tests/csky/run.sh, run_qpsk.sh): signal, count, mode.\n"
                    "# tests/csky/budget.py fails a mode %d %% over. Written by budget.py --update\n"
                    % round((MARGIN - 1) * 100))
            for (sig, name), v in sorted(got.items()):
                f.write("%-7s %7.1f %s\n" % (sig, v, name))
        print("budget: wrote %d counts to %s" % (len(got), BUDGET))
        return 0
    budget = load()
    bad = 0
    for key in sorted(set(budget) | set(got)):
        sig, name = key
        b, g = budget.get(key), got.get(key)
        if b is None or g is None:
            print("%-7s %-20s %s" % (sig, name, "no budget" if b is None else "not measured"))
            bad += g is None
            continue
        over = g > b * MARGIN
        bad += over
        print("%-7s %-20s %7.1f budget %7.1f (%+5.1f %%)%s" % (sig, name, g, b, 100 * (g / b - 1),
                                                         "  OVER" if over else ""))
    print("budget: %s" % ("passed" if not bad else "%d over or missing" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
