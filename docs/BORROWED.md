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

NET/ROM and INP3 (src/pkt/netrom_*.c, docs/NETROM-PLAN.md) are our own, written from the protocols' documentation:
the NET/ROM packet formats and routing behaviour as published and as seen on air and in LinBPQ's behaviour, and the INP3
specification (DB7KG's "internode protocol" paper). packet.net's design and wire-spec documents (AGPL) were read for
facts (byte layouts, timers, interop quirks), and uAX25's and pico-node's headers, sizes and test names were looked at
for scope, but none of their code was opened while writing ours and none is copied. Byte-level test vectors are
protocol facts, and are checked against LinBPQ on the interop bench (tests/bpq).

# Permissively licensed code in the tree

- **tinf 1.2.1** (Jørgen Ibsen, github.com/jibsen/tinf at 57ffa1f, zlib licence: `src/pkt/tinf_LICENSE`): the WhatsPac
  client's inflate. `src/pkt/tinf.h`, `tinfzlib.c`, `tinf_adler32.c` (its `adler32.c`) and `tinflate_c.h` (its
  `tinflate.c`, built through `src/pkt/pkt_inflate.c`) are unchanged but for two added comment lines at the top of each, and in `tinflate_c.h` one word: its decoder state is `TINF_DATA_STORAGE` (static in `pkt_inflate.c`, so it isn't 1.6 KB on the radio's UI task stack)
  (the SPDX identifier and where it came from), which the licence's "altered source versions must be plainly marked"
  covers.
- The WhatsPac client's compressor (`src/pkt/pkt_deflate.c`) and JSON code (`src/pkt/pkt_json.c`) are our own, written
  from RFC 1950/1951 and RFC 8259. The protocol is WPS's documentation (github.com/k-ahn2/wps, MIT), and whatspyc's
  codec (github.com/allthefurlongs/whatspyc) for its framing. Neither's code is copied. WPS itself is run, not
  copied, by the tests, and its sample channel list is test data (`tests/wps/channels.json`, MIT, REUSE.toml) (`tests/wps_capture.py`, `tests/wps_bpq.py`, `tests/wps_split.py`: `WPS_DIR`).
