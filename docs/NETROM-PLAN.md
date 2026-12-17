<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# NET/ROM and INP3 on the radio: notes

Status: notes only, not scheduled (user, 2026-12-09: "I'd still like to pursue this but not immediately").

## Feasibility and scope (2026-12-17, issue PACKET-P#18)

Verdict: feasible. Supersedes the A/B/C options at the end of this file; the study below stays as background.

**Source (superseded, see Licence decision below).** The first idea was to port uAX25's `core/src/netrom/` (4,001
lines, measured at about 21 KB of flash and the RAM figures below). Those numbers still size our own implementation.

**Radio-side gaps.** `ax25_link` is already per-instance: add a pool and demux by address; add PID 0xCF (it hard-codes
0xF0 and `deliver` gives no PID); the RAM and flash figures below predate the soft modulator, adaptive EQ and screen
capture and must be re-measured with a build.

**The tiny node.** Transit, NODES origination and INP3 need no console. Users who connect to the radio get four
commands, single letters:

| Cmd | Does |
|---|---|
| `N` | nodes (alias:call, quality or INP3 time); `N <alias>` shows the routes |
| `P` | ports (radio; serial link when up) |
| `C <alias or call>` | L4 circuit through the routing table, bridged to the user's link |
| `C <port> <call>` | direct AX.25 connect out of that port, skipping NET/ROM (wanted, user 2026-12-17) |
| `B` | disconnect |

Unknown command: an abbreviated list, the single letters (`? N P C B`). The bridge for `C` is the real work (uAX25's
`connector.c` and `circuit_manager.c` give connect-by-alias and circuits; the user-link-to-circuit relay with flow
control is new). The radio's existing Terminal is the client side, so it serves as the local sysop view (add NODES,
ROUTES, NEIGHBOURS, INP3 commands) but not for incoming users.

**Dual band.** (1) Preferred: one node; radio B is a plain KISS modem on the serial port and radio A treats it as port
2 (uAX25's `kiss_port.c` is the model; routes keyed per port and callsign, as in BPQ). (2) Fallback: two full nodes
with different SSIDs and aliases, interlinked over serial as an AX.25 port; works with no special support but is two
nodes. Open hardware question, test first: UART0 on the two-pin K1 jack (115200) is the only usable UART (USB is not
wired, GPS is UART1), PTT shares a line with serial data, and the jack's pinout and levels are not known; whether a
crossover cable between two radios works must be tried on the bench. Linked mode would take over the K1 port from
KISS, the Terminal and the debug link.

**INP3 caveats.** About 1,000 lines, but each INP3 neighbour needs a standing interlink (RAM and air time): keep to 2-3.
BPQ's INP3 is the shaky end, and packet.net records an unresolved divergence (cost added on receive by packet.net, on
send by BPQ). Do vanilla NET/ROM first, INP3 last.

**Measured (2026-12-17).** Image: CI's build of PR `aprs-queries` (5fdaa3ca, `rfoundry_dm32_packet.map`/`.elf`). Node
size: uAX25's `core/src/netrom/*.c` plus `nc_text.c`, `arm-none-eabi-gcc` 10.3 `-Os -mthumb` (Cortex-M3; the CK803S
code size will differ a little).

| | Free | Node needs |
|---|---|---|
| Flash | 880 KB region, 583 KB used: **about 297 KB free** | **about 21 KB** for all of NET/ROM and INP3 (routing 5.5 KB, circuits 3.2 KB, INP3 4.3 KB, connector 1.8 KB, wire 1.4 KB, `nc_text` 1.7 KB); plus the port glue, the tiny node's commands and the link pool |
| RAM | 280 KB region, 210.5 KB placed (158.6 KB static, 33 KB task heap): **about 76 KB unreserved**; modem SRAM about 5.6 KB | **about 17-25 KB**, below |

RAM, from `sizeof` on ARM: a routing destination with 3 routes is 92 B (32 destinations about 2.9 KB; uAX25's default of
128 is 11.8 KB, so cap it); a neighbour 56 B plus 40 B of INP3 state; a circuit 160 B plus its window (24 B and a
payload of up to 236 B per unacknowledged frame, about 1.2 KB at window 4); the connector, INP3 engine, scheduler and
service together about 0.4 KB. Links dominate: 2.2 KB each today, so a user link, an outbound `C` link and 3 interlinks
is about 11 KB, or about 7 KB with lean interlinks (window 2, 256 B ring). Sum for 32 destinations, 8 neighbours, 4
circuits: about 21 KB with today's links, about 17 KB lean. It fits in the unreserved RAM without removing any
feature; the node's `nc_alloc` needs a heap there (the task heap is only 33 KB), so give it a static arena or grow
`.rtos_heap`. Not measured: the CK803S's real code size, and CPU.

**Order.** 0: K1 serial test, re-measure RAM and flash, decide the licence. 1: link pool, PID 0xCF, `netrom/` port,
NODES receive (gives the pick list). 2: NODES transmit, forwarding, L4 circuits, the tiny node's commands. 3: radio B
as a KISS port. 4: INP3.

## Licence decision (user, 2026-12-17)

Not uAX25: a new MIT implementation, `src/pkt/netrom_*.c`, written from the protocol documents and checked against
LinBPQ, with its own host tests. The image stays MIT (docs/BORROWED.md). This supersedes "port `netrom/` from uAX25"
in the scope and order above; uAX25 stays a reference for scope and behaviour only, and its code is not read while
writing ours. Cost: the INP3 interop quirks uAX25 already learned must be found again on the bench (tests/bpq).

## Progress

**2026-12-17, step 1a: the link pool (branch `netrom`).** `src/pkt/ax25_pool.c` (new): N links from one address, demux
by peer, an incoming SABM taken by a free slot or answered DM when none is free (`ax25_link_refuse`), `ax25_pool_connect`
for links we open (one per station), per-link callbacks with the slot index and the I frame's PID. `ax25_link` gained:
`pid` (I frames sent; 0xF0 until set) and `rx_pid`; `ax25_link_send_msg` (one datagram = one I frame, boundaries kept,
no stream ring: NET/ROM packets must not be merged or split); `AX25_LINK_SLOTS`/`PACLEN_MAX`/`SEND_RING` overridable
(defaults unchanged, so the terminal, mail and WhatsPac links behave as before). Host tests `tests/test_pool.c` (44
checks incl. a lossy channel with datagrams; ASan/UBSan, VM) and the existing `test_link` (39) pass. ARM (Thumb-2,
`-Os`): `ax25_link.o` 3.4 KB, `ax25_pool.o` 0.7 KB. A link is 2160 B today; with `SLOTS=2 PACLEN_MAX=255 SEND_RING=16`
632 B, but those are compile-time and global: a node image using lean links gives the terminal link the same limits,
so keep the defaults until the radio's other users of `ax25_link` are decided (RAM is not tight: see Measured).

**Frame size.** `paclen` and the slots are bytes, so a link sends at most 255 information bytes; a NET/ROM datagram
is 20 + up to 236 = 256. Set the circuit fragment size to 235 or less (receiving up to 256 works). Peers take any size.

**2026-12-17, step 1b: wire codecs and routing table, our own (MIT).** `src/pkt/netrom_wire.c`: addresses and aliases,
the NODES broadcast, layer 3 and 4 headers, the connect request. `src/pkt/netrom_route.c`: neighbours per (port, call),
destinations with 3 routes, quality `(adv x link + 128) / 256`, routes back through us refused, obsolescence (6 on
hearing, down one per NODES interval, not advertised under 4, gone at 0), best-route lookup by call or alias, our NODES
broadcast in frames of 11. Host tests `tests/test_netrom.c` (107 checks: hand-worked byte vectors, 30,000 random inputs
and every prefix of a valid frame under ASan/UBSan, quality arithmetic, ageing, a three-node chain, capacity). ARM
`-Os`: `netrom_wire.o` 0.7 KB, `netrom_route.o` 1.6 KB; `nr_table_t` 1,044 B (32 destinations, 8 neighbours).
Not yet: checked against LinBPQ on the bench (tests/bpq); the INP3 parts.

**2026-12-17, step 2: layer 4 circuits and the tiny node, all host-tested.** `src/pkt/netrom_circ.c`: circuits (connect,
windowed acknowledged data mod 256, NAK, choke, resend on T1, n2 tries, refusal when full, stale-frame rejection, flow
control by not acknowledging data the application can't take). `src/pkt/pkt_node.c`: the node, with `ax25_pool`,
`netrom_route` and `netrom_circ` under it: NODES in and out (UI to `NODES`, PID 0xCF, on a timer: 5 s after start, then
30 min), interlinks opened on demand and queued for (6 datagrams, 90 s), L3 forwarding with TTL and no-route counters,
users told from neighbours by whether they are in the routing table, and the commands `N [name]`, `P`, `C <node>` (a
circuit), `C <port> <call>` (a direct link), `B`, with `? N P C B` for anything else; a user's `C` bridges both ways, and
whoever hangs up releases the other end; an incoming circuit gets the same commands, so a user at one node can `C` on
from another. `ax25_link` now sends frames up to 256 bytes (`paclen` and slot lengths are 16 bits) so a full-size
transit datagram (20 + 236) fits one I frame. Tests (`tests/test_node.c`, 65 checks): four nodes in a line with a user and
two listening stations, each hearing only its neighbours: routes converge to the hand-worked qualities (192, 144, 108),
every command, a circuit across three interlinks to D and from D on to a station beside it, 1,500 bytes each way end to
end, hang-ups in both directions, a full node refusing, an 8% loss network, and a cut path. All suites also run under
ASan/UBSan (VM). ARM `-Os`: the node and everything under it is 13.5 KB of code; `pkt_node_t` is 24.2 KB of RAM (4
links 12.8 KB, 4 circuits 4.0 KB, 8 sessions 4.6 KB, the table 1.0 KB, queued datagrams 1.7 KB).

Limits to know about: one port; no digipeaters on interlinks; INP3, L3RTT and a `$N`-style capability handshake are not
there (vanilla NET/ROM only: neighbours' INP3 frames to `L3RTT-0` are dropped as no-route); a user that outruns a
circuit's window is buffered up to 512 bytes and then dropped; no idle timeout for users; `snprintf` is used for the
messages (the radio's libc must provide it, or swap in its own formatter).

**2026-12-17, step 3: in the radio, and against LinBPQ.**
- **Patch 0136** (`patches/0136-netrom-node.patch`): Settings > Packet > **Node** (On/Off, off by default) and codeplug keys
  0x700D (node) and 0x700E (alias, up to 6 characters; empty = the callsign). The node's address is the callsign and
  the Packet SSID. `aprs_ax25.c` feeds it every frame heard on a PACKET channel (before the radio's own link), sends
  its frames through the transmit queue (`K_L2`, so TXDELAY, persistence and the busy check apply as for the link), and
  ticks it. While it is on, the Terminal and the Mail client don't connect (they would share the address). Strings for
  the label are in the four .po files. The CK803S image builds (the toolchain container, zero warnings): flash
  593,020 to 604,952 bytes (+11.9 KB), static RAM +24.2 KB (RAM used 235,400 of 286,720; about 44 KB left). RadioFoundry's
  host tests on the patched tree pass (settings, codeplug keys, UI flows, debug link, APRS and packet radio tests, the
  packet-UI simulator) and so do ours (tools/ci.sh checks, packet-tests, rf-tests; image).
- **LinBPQ interop** (`tests/node_bpq.py`, `make -C tests interop-node`; in `tools/extended.sh`): 19 of 19 checks on
  the first run. NODES both ways (we learn M0BPQ, BPQ lists PKT:G0NOD-1); BPQ's console connects over AX.25 (banner,
  prompt, `?`, `P`, `N`, `B`); BPQ's console connects through NET/ROM (`C PKT`: BPQ opens an interlink and a circuit to
  us, our prompt, a command); and at our prompt `C BPQ` opens a circuit to BPQ's own node, which answers a command.
  So layer 3, the interlink handling, layer 4 connect, data and disconnect interoperate with BPQ.

**2026-12-17, step 4: INP3, our own, against LinBPQ.** Written from DB7KG's paper (the Internode Protocol; fetched
as a PDF and read, docs/BORROWED.md), not from any implementation.
- `src/pkt/netrom_inp3.c`: the L3RTT frame (destination `L3RTT-0`, text `$N` and padding) and the RIF (0xFF, RIPs of
  callsign, hops, time in 10 ms units MSB first, optional fields, 0x00). The paper's optional field is `[overall length][type]
  [data]`, so a length byte of 0 can only be the end of the RIP: that settles the alias-versus-EOP ambiguity packet.net's
  notes flagged (it reads type first). 68 byte-level checks (hand-worked vectors, 30,000 random inputs, every prefix).
- `netrom_route.c`: time routes per (destination, neighbour) with the route time the neighbour told us; target time =
  that + our smoothed time to it (SNTT: the first sample doubled, then 7/8 old + 1/8 new); lowest target time wins
  (`prefer_inp3`, default on); the horizon (600 s) and a hop limit (30) make a route negative; what each neighbour was
  last told is kept so an update goes out only when it has moved by more than an eighth (at least 30 ms), at once when
  worse and when withdrawn; a route is never told back to the neighbour it came from (the best alternate goes instead,
  or the horizon), and each propagation adds one 10 ms step and one hop. A destination stays in the table until
  neighbours who were told of it have been told it's gone. 41 table and RIF checks.
- `pkt_node.c`: with `inp3` on it opens an interlink to each neighbour it hears to find out whether it speaks INP3
  (closing it again if not, 30 s), keeps the link up if it does, probes every 5 min (20 s in the tests), reflects
  neighbours' probes unchanged, resets a link whose probe goes unanswered for 180 s (the paper), sends its own RIP and
  then changes once a second, and drops a neighbour's routes when the link goes. Four nodes in a line (`tests/test_node.c`,
  now 82 checks): all neighbours measured, times grow with distance (A to D three hops, alias carried), circuits routed
  by time, and a cut path withdraws the route at both A and B.
- **Patch 0137**: Packet > Node is Off, On or On + INP3 (codeplug key 0x700D is an enum 0-2).
- **LinBPQ** (`make -C tests interop-inp3`, BPQ with `PREFERINP3ROUTES=1` and a locked `ROUTES:` line with the INP3 flag):
  7 of 7. BPQ reflects our probes (SNTT 15-30 ms on loopback), our node recognises BPQ's probe and its `$N`, takes
  its RIF as a one-hop time route (`BPQ:M0BPQ`), and sends it ours. Two things only the bench showed: BPQ's L3RTT
  has opcode 5 (not 2) and sets high bits in the destination's SSID byte, so a frame is told by its destination alone;
  and BPQ sends no RIF until its own probe has been reflected, so a node that drops unrecognised probes gets nothing.
  Not yet checked against BPQ: that BPQ accepts the time we send in a RIP (it should list us as an INP3 route), a
  multi-hop RIF through BPQ, and XRouter.

The image with all of it (CI container, zero warnings): flash 608,448 bytes (+15.4 KB over the same build without the
node), static RAM 236,768 of 286,720 (+26 KB, about 40 KB left). Every CI step passes on the patched tree (checks,
packet tests, RadioFoundry host tests, image).

Not done: more than one port; an on-air test between two radios; the dual-band link over K1 (hardware: its pinout and
whether a crossover cable works are still unknown); a UI place for the alias and for node status (neighbours, circuits,
counters); digipeaters on interlinks; user idle timeouts; INP3-only neighbours' NODES handling (a neighbour with INP3 on
still gets and sends NODES); IP over INP3.

**Next:** flash a radio and run the node on air (the bench has two radios): NODES between them, a user connect, a
circuit; then the K1 test and the second radio as a KISS port.

## Original notes (2026-12-09)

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
