<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# Code borrowed under GPL / AGPL

DM32-packet is a private fork, so it may borrow from GPL and AGPL projects (pdn-soundmodem, Dire Wolf, QtSoundModem).
Each borrowed function is listed here and marked at the function with `AGPL-derived:` or `GPL-derived:` and its
source, so it can be rewritten if the image is ever distributed under RadioFoundry's MIT terms.

| Function | File | Source | What was taken |
|---|---|---|---|
| (none yet) | | | |

Ideas taken from pdn-soundmodem without its code (docs/QPSK-RECEIVER.md): QPSK 3600's decision-quality DCD with a
deframer reset when it falls, and its timing diversity (measured, not built). pdn-soundmodem's decoder is also run
on the QPSK bench's audio (`tools/qpsk_pdn.sh`).

Used as test data only, not code: pdn-soundmodem's recorded samples (`ref/pdn-soundmodem/samples`, through
`tools/corpus_check.py`).
