<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# GPL and AGPL references

PACKET/P is public and MIT licensed, so it holds no code derived from GPL or AGPL projects (pdn-soundmodem, Dire Wolf,
QtSoundModem, MMDVM-TNC, LinBPQ): an MIT image with GPL code in it would have to go out under the GPL. Reading those
projects for facts, numbers and ideas is fine, and is noted here and where it was used. A function written from one
would be marked `GPL-derived:` or `AGPL-derived:`, and CI refuses those markers. None exist.

Ideas taken from pdn-soundmodem without its code (docs/QPSK-RECEIVER.md): QPSK 3600's decision-quality DCD with a
deframer reset when it falls, and its timing diversity (measured, not built). pdn-soundmodem's decoder is also run
on the QPSK bench's audio (`tools/qpsk_pdn.sh`).

Used as test data only, not code: pdn-soundmodem's recorded samples (`ref/pdn-soundmodem/samples`, through
`tools/corpus_check.py`).
