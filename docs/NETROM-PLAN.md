<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# NET/ROM and INP3 on the radio: notes

Status: notes only, not scheduled (user, 2026-12-09: "I'd still like to pursue this but not immediately").

The idea: a proper connected-packet node on the DM-32 itself, with NET/ROM routing and INP3, alongside today's
AX.25 connected mode (one link, `src/pkt/ax25_link.c`), the Terminal, the mail client and KISS.

**How it would be used (user, 2026-12-09).** The radio sits in a fixed location on a battery eliminator, with APRS
and other retuning features off. That removes the usual objections to a handheld as a node: it stays on one
frequency, power doesn't matter, and it doesn't move. The constraints left are RAM, CPU and the single radio
channel.

## What M0LTE has (studied 2026-12-09)

### pico-node (packet-net/pico-node; the user's fork in ../RP2350-node)

- Rust, a port of the C# packet.net library (the reference). NET/ROM is in
  `crates/ax25-node-core/src/netrom/`: 17.3k lines with tests.
- `wire/`: NODES broadcasts (21-byte entries, 11 per frame), the L3/L4 headers (20 bytes, payload up to 236),
  INP3 RIF/RIP (`inp3_rif.rs`), L3RTT and the INP3 options.
- `routing/table.rs`: a fixed-size table, `NetRomRoutingTable<MAX_DESTS, MAX_ROUTES, MAX_NBRS>`, with quality
  decay, obsolescence sweeps, and the INP3 time and hop metric beside quality; `inp3_route_selector.rs` and
  `inp3_sntt.rs` (the RTT smoother).
- `originator.rs` sends NODES, `forwarding.rs` does L3 transit, `connector.rs` connects by alias.
- `transport/`: L4 circuits (`circuit.rs`, `circuit_manager.rs`) with windowing, choke, NAK, fragmentation,
  reassembly and optional compression.
- INP3: `inp3_engine.rs` sends an L3RTT probe to each neighbour, reflects theirs, takes SNTT as RTT/2, and drops a
  neighbour after 180 s without a reflection. `inp3_update_scheduler.rs` sends positive and negative RIF updates,
  debounced. INP3 is off by default at runtime.
- Defaults: 128 destinations x 3 routes, 32 neighbours, 16 circuits, 8 AX.25 sessions. The fork runs with a 320 KiB
  heap and about 360 KB of static RAM on the RP2350.
- Its footprint, estimated from the struct layouts: about 11 KB for the routing table, 1.5 KB for 32 neighbours,
  about 1-1.5 KB per circuit at window 4 (more in the worst case, reassembly is capped at 8 KiB), INP3 about 40 B
  per neighbour.
- What is heavy by nature: INP3's L3RTT and RIF travel as PID 0xCF I-frames on a standing AX.25 link to each
  neighbour, so every INP3 neighbour costs a full connected link. Also L4 send windows and reassembly, and a big
  destination table.
- Already proven: the RP2350 node interoperates with LinBPQ (10/10).

### ax25sdl (packet-net/ax25sdl)

- Tooling and code generation from the AX.25 v2.2 SDL figures with errata (data link, MDL/XID, link multiplexer,
  physical, reassembler): tables for C#, Go, TS, Rust, C, Python and JSON; 25 golden traces
  (`traces/*.trace.yaml`, expectations from the spec text); a .NET reference interpreter, a two-station explorer and
  a TLA model. No NET/ROM.
- The C output (`spec/c/src`, about 450 KB of source) is descriptive data (strings for verbs, guards and citations),
  far too big for the radio.
- Useful here: a checklist to audit `src/pkt/ax25_link.c` transition by transition, and the golden traces ported to
  a host test as an AX.25 conformance check. `vectors/ax25-mod8.json` and `vectors/xid.json` in the RP2350-node tree
  (from the packet.net corpus) make codec vectors.

### Other M0LTE / packet-net repos

Marginal: `packet-net/aprs-c` (MIT, C99, APRS), `m0lte/f6fbb-interop`, `m0lte/model-packet-node`, `m0lte/linbpq`,
`m0lte/xrouter-docs` (INP3 behaviour notes, no licence: read only).

### Licences

| Repo | Licence | Effect here |
|---|---|---|
| pico-node, packet.net, ax25-ts | AGPL-3.0 | Porting its logic makes the radio image AGPL-3.0: every distributed binary (for example from the PACKET/P site) needs AGPL source terms. Mechanically compatible (MIT and GPL-2.0-or-later code can go into AGPL-3.0) |
| ax25sdl (tools and generated tables) | BSD-2-Clause | Free to use |
| packethacking/ax25spec | none declared | Read only |

For an MIT radio image, write the C from the protocol documents and behaviour seen on air or in LinBPQ, using
ax25sdl freely and pico-node only as a reference for behaviour (DM32-packet is not clean-room, but copied code must
be flagged; see docs/BORROWED.md).

## A node on the radio: what it would take

Features: hear NODES into a destination table; send NODES; L4 connect, accept and transit; a standing interlink per
neighbour; INP3 L3RTT and RIF; `ax25_link` widened from one link to several.

RAM estimate in compact C (callsign 7 B, alias 6 B, a route = neighbour index + quality + obsolescence + INP3
time/hops, about 6 B):

| Item | RAM |
|---|---|
| 32 destinations x 2-3 routes | about 0.8-1 KB |
| 8 neighbours with INP3 timing | about 0.3 KB |
| L4 circuits: 2 x (40 B + 4 x 256 B window + small reassembly) | about 2.6 KB (4 circuits about 5.2 KB) |
| NODES / RIF build buffer | about 0.3 KB |
| AX.25 links (today's record is about 2.2 KB: 8 x 128 B slots + a 1 KB ring) | 1 user + 2-3 interlinks: 6.6-8.8 KB; INP3 to all 8 neighbours: about 17 KB |
| **Total** | **about 11-14 KB; 20 KB or more with INP3 to every neighbour** |

Flash: an estimated 30-50 KB. Drop compared with pico-node: compression, the 128/32/16 caps, 8 KiB reassembly,
modulo-128 and SREJ, application calls and mailbox-as-application.

## Room on the radio (build p73, 2026-12-09)

SRAM is 288 KB: the stock DMR voice codec's window takes 83.5 KB at the top, RadioFoundry 211 KB. Of that, 158.6 KB
is static, the task heap 33.3 KB (7.0 KB free, 5.0 KB at the lowest), and about 7.9 KB is unallocated at the top:
about 13-15 KB free in all, plus about 6 KB of the modem SRAM (cold state only). Biggest users: the display
framebuffer 34 KB, APRS 20.6 KB, DMR about 27 KB (stack 14 KB, vocoder glue 7.7 KB, dmr_glue 2.5 KB, tasks), USB
networking (TCP, HTTP, web control, rigctld, SNMP) about 14 KB, USB audio 6.6 KB.

So a node didn't fit then. Since patch 0073 (2026-12-09, CONFIG_CODEC_HOST=n) DMR voice is out: the vocoder and the
codec's RAM window went, RadioFoundry's RAM region grew from 211 KB to 280 KB, and about 90 KB of it is free (not yet
given to the heap). That is room for a node; the USB network services (about 14 KB) are the next thing to remove if
needed.

## Options

- **A. A NET/ROM node on the radio**, as above: after freeing RAM (DMR voice at least), with N links and a
  conformance effort; AGPL if pico-node code is ported. The fixed-location use makes this reasonable.
- **B. The full node on the RP2350 + hat**, with the radio as a NET/ROM-aware end node: it hears NODES into a small
  table (16-32 entries, about 0.5-1 KB) for a "Nodes" pick list (later the GPS-distance idea in
  CONNECTED-PACKET-PLAN.md), connects over AX.25 to the best node and sends `C <alias>`. Later, optionally,
  originating one L4 circuit through one neighbour (no transit, no NODES origination, no INP3): about 1.5 KB more.
- **C. Both:** B first (cheap, useful on its own), then A's routing and INP3 once RAM is freed, with 2-3 INP3
  neighbours at most.

The study recommended B for a roaming handheld; with the user's fixed, mains-powered set-up, A (or C) is the goal.
To decide when this is picked up: how much to remove for room, how many neighbours and circuits, and the licence
(port from pico-node under AGPL, or write MIT C from the documents).
