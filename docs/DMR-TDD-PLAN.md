<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Plan: a full-duplex TDD data link on the DMR baseband (started 2026-12-08)

Status: research and planning only. Nothing here is built, and no radio test has been run for it.

The idea: two DM-32UVs share one simplex frequency and use DMR's two 30 ms TDMA slots as time-division duplex.
Radio A sends in slot 1 and listens in slot 2; radio B does the reverse. Each radio sends one burst every 60 ms and
hears the other's burst between its own. DMR's voice and data layers are not used. Each burst carries our own
payload: a byte stream of AX.25 frames for the connected-mode layer (src/pkt/ax25_link.c) and KISS.

## Conclusions

- **Feasible, with one real unknown.** Every piece the link needs is already in the HR_C7000 driver and has been on
  air for the single-frequency repeater (SFR): a TX slot built from the receive slot, receiving between our own
  bursts, a chosen sync per burst, and empty slots. The chip carries 24 arbitrary bytes per burst as a DMR "rate 1"
  data block, and it does the sync, slot timing and 4FSK demodulation in hardware.
- **Payload is 192 bits per burst, not 216-236.** In layer 2 mode the chip owns the 48 sync bits and the 20 slot type
  bits. It also takes 4 of the 196 info bits. A fully raw burst needs the physical layer mode, and on the HR_C7000
  that mode is proven for transmit only (section 2.2).
- **Expected throughput:** 3.2 kbit/s raw each way. That is 2.4 kbit/s each way after RS(24,20) and a 2-byte header,
  so 4.8 kbit/s both ways together. AX.25 information gets about 2.0-2.2 kbit/s each way (section 4.8). Latency is
  the gain: a short frame arrives 90-180 ms after it is queued, and a lost burst is resent 180 ms later.
- **It is not faster for one-way bulk transfer.** 9600CI with a large window moves more one-way data (about 2.8-4.3
  kbit/s, estimated). TDD wins on interactive latency, two-way traffic, no collisions, and CPU. Listening costs about
  1 % against 28 % for 9600CI's soft modem (docs/TODO.md item 14).
- **Acks can't go in the gaps between slots** (about 2.5 ms): one ack needs about 7.3 ms even on the DMR switching
  path. TDD's second slot is the fast ack channel. A software-timed asymmetric link (200 ms C4FSK blocks with a short
  ack window) could reach about 5-7 kbit/s one way, at more cost and risk (section 8).
- **Biggest unknown:** whether two radios stay slot-aligned for minutes while both send continuously, with clean
  reception in the listen slot. The follower's TX slot phase may be latched at key-up and then drift with the
  crystals. Each radio's receiver also has only about 1.3 ms to settle after its own burst. No test so far has kept
  two RadioFoundry radios keyed against each other for longer than one call.

## Evidence marks

| Mark | Meaning |
|---|---|
| **[code]** | Read in the code at the cited lines |
| **[air]** | Measured on a radio or the SDR bench, as recorded in RadioFoundry's spec docs |
| **[doc]** | In the spec or the datasheet, not measured |
| **[assumed]** | Our inference; Stage 0 checks it |
| **[est]** | An estimate; to measure |

Paths are relative to DM32-packet. `build/rf` is RadioFoundry at the pin plus our patches (tools/prepare.sh).

## 1. Frame timing

```
time (ms)    0        30       60       90       120      150      180
slot         TS1      TS2      TS1      TS2      TS1      TS2      TS1
A (leader)   TX a0    listen   TX a1    listen   TX a2    listen   TX a3
B (follower) listen   TX b0    listen   TX b1    listen   TX b2    listen
```

- A burst is 27.5 ms of symbols in a 30 ms slot. That leaves about 2.5 ms between one burst's last symbol and the
  next burst's first. **[doc]**
- The chip sends a burst in the slot after the one in which it was armed. The burst armed at tick k is on air from
  tick k+1 to k+2. **[code]** `build/rf/drivers/modem/hrc7000/hrc7000_dmr.c:682` (TXS_DRAIN comment), and the SFR
  repeat measured 90 ms after the inbound burst. **[air]** `build/rf/docs/spec/gotchas.md` 14.3.
- So an answer can't go out in the very next slot. B decodes a0 at about t = 30 ms, but B's burst at 30 was armed at
  tick 0. B's first chance to acknowledge a0 is b1 at 90. A decodes b1 at about 120. A's burst at 120 was armed at
  tick 90, so A's first chance to act is a3 at 180. **ARQ round trip: 3 frames (180 ms).**

## 2. Raw payload (question 1)

### 2.1 What the chip does in layer 2

- The CPU builds every burst's information bits. The chip adds the FEC for the burst type, the sync, the slot type
  and the slot timing. **[doc]** `build/rf/docs/spec/modem-hrc7000.md:42-44`.
- For a **rate 1 data block (data type 10, SEND_TYPE 0xA0)** the chip adds **no FEC**, only the slot type. The CPU
  supplies 24 bytes. **[doc]** modem-hrc7000.md:282 and :843 (the FEC table, "Rate ½ / ¾ / 1 data | BPTC / trellis ¾
  / none, slot type").
- The driver already sends it: `arm()` copies `hrc7000_dmr_payload_len(DMR_BURST_RATE_1_DATA)` = 24 bytes to TX RAM
  and writes SEND_TYPE = 0xA0. **[code]** hrc7000_dmr.c:131-143, :405-465.
- The chip needs no data header, LC or CRC in front of a rate 1 block on transmit. The CRC-9 and CRC-32 of ETSI data
  are the CPU's job (modem-hrc7000.md:801-806), so with our own payload we simply leave them out. **[doc]** Whether a
  receiving chip deframes rate 1 blocks with **no data header** before them is **[assumed]**. The slot type names the
  data type of each burst, so it should. Stage 0 checks it first.
- The full 264-bit burst (sync and slot type ours as well) needs the physical layer mode (WORK_MODE 0x22). On the
  HR_C7000 it is proven for **transmit only**: the split duplex TX half, 10,015 slots without an underrun. **[air]**
  modem-hrc7000.md:419-504. Receiving in that mode would mean the FM receive copy and the soft modem (the air
  provider: modem-hrc7000.md 10.1), the CPU-heavy path TDD should avoid.

### 2.2 Payload options

| Option | Bits per burst | Who does what | State |
|---|---|---|---|
| **Layer 2, rate 1 data (chosen)** | 192 (24 bytes) | chip: sync, slot type, timing, (de)modulation; us: all FEC | TX path in the driver **[code]**; rate 1 never sent radio to radio by RadioFoundry (confirmed IP uses rate 1/2, modem-hrc7000.md:814-816) |
| Layer 2, rate 1/2 data | 96 (12 bytes) | chip also does BPTC(196,96) in hardware | Sent and received exactly **[doc]** modem-hrc7000.md:813 |
| Layer 2, rate 3/4 | 144 | chip trellis | **Broken on TX**: the encoder starts in a random state **[air]** modem-hrc7000.md:810-818 |
| Physical layer mode | 264 (216 info + 48 sync), up to 288 with guard | us: everything | TX proven **[air]**; chip RX in that mode unknown; soft-modem RX costs about 28 % CPU (docs/TODO.md item 14) |
| BS mode, `bs_tx_data_source` = 1 | 196 uncoded | chip: sync, timing | Datasheet only; BS TX needs its own start sequence **[doc]** modem-hrc7000.md:368-369, :383 |

Rate 1 gives up 24 of the 216 info and slot-type bits (11 %) and gets demodulation and sync for free. The 20 slot
type bits still carry something useful: the 4-bit color code, which the chip can filter on (section 2.5).

### 2.3 What the chip checks on receive

| Check | Behavior | Evidence |
|---|---|---|
| Sync | Deframes on MS, BS, TDMA1 or TDMA2 data sync. TDMA1/TDMA2 detection needs bit 31 of the high halves, which RadioFoundry sets | **[air]** modem-hrc7000.md:113-120 |
| Color code | LOCAL_CC cc_opt 0: deframes only the matching code; cc_opt 1: any code, reported in RX_TYPE_INFO b7:4 | **[doc]**/**[code]** modem-hrc7000.md:139; hrc7000_dmr.c `set_cc` |
| Slot type | Golay flag (RX_TYPE_INFO b29) | **[doc]** modem-hrc7000.md:295 |
| Rate 1 block | `data_block_error` (b24) means nothing for our payload. The driver marks it informative and passes every burst up with its flag | **[code]** hrc7000_dmr.c:117-121 ("the packet CRC-32 decides"), :829-833 |
| `host_crc` | Applies only to bursts the chip adds a CRC-16 to (headers, CSBK). Not relevant to rate 1 | **[code]** hrc7000_dmr.c:440-446 |
| Payload | 24 bytes in RX RAM at 0x160004B0. The receive tap also holds each burst's 196 info bits as soft values | **[air]** modem-hrc7000.md:731-745 |

Soft values exist, but **while the radio transmits the tap reads in another format** (7-bit, modem-hrc7000.md:753),
and TDD always transmits. So soft decisions are a later option, not part of the base design. **[air]**

### 2.4 Which sync

Use the **ETSI direct mode syncs**: TS1 data sync for the leader and TS2 data sync for the follower.

- They name the slot. The driver turns RX_TYPE_INFO's sync type into `ts` = 1 or 2 with no CACH. **[code]**
  hrc7000_dmr.c:733-741. modem-hrc7000.md:263-264 recommends this for a direct mode start. **[doc]**
- They tell the two directions apart, so a radio can drop its own echo by sync alone. An HR_C6000 has been seen to
  report its own transmission back (gotchas 14.2). **[air]** For the HR_C7000 that is unknown.
- The driver sends any family through `dmr_tx_burst_t.sync_override` (it rewrites SEND_DATA_SYNC only on a change).
  **[code]** hrc7000_dmr.c:391-408; on air with an SFR's TS2 outbound. **[air]** modem-hrc7000.md:122-125.
- Not MS sync: it carries no slot number, and both directions would look alike.
- Not BS sync: the chip then looks for a CACH, and a direct BS sender's TC is junk (issue 928, hrc7000_dmr.c:702-712).
  BS sync also risks the repeater-mode switch an SFR must avoid (gotchas 14.7).
- It is the datasheet's DCDM (dual-capacity direct mode) receive set-up. RadioFoundry already runs it on every
  channel (RF_MODE b11 and TDMA1/TDMA2 detection). **[doc]** modem-hrc7000.md:84-100.

### 2.5 Color code

One color code per TDD channel is a free link filter in hardware: other DMR traffic and other TDD pairs on other
codes are never deframed. The DM-32 channel record has no free place for it today (section 5.6). Stages 0-2 use one
fixed code.

## 3. Timing (question 2)

### 3.1 Who leads, and how the slots line up

| Role | Driver call | What the chip does | Evidence |
|---|---|---|---|
| Leader (the station that starts the link) | `tx_begin(DMR_TIMING_OWN, 1, …)` then `tx_listen()` | LAYER2_CONTROL 0xC3 (we own the slot clock), then 0xCB (b3: the receive slot edges follow the received sync). Its own TX stays on its crystal | **[code]** hrc7000_dmr.c:1265-1271, :1288-1298; modem-hrc7000.md:190-195. The 0xCB listen fix has no on-air result recorded **[doc]** |
| Follower | `tx_begin(DMR_TIMING_ALIGNED, 2, DMR_ACCESS_IMPOLITE)` then `tx_listen()` | LAYER2_CONTROL stays 0xC0 (passive, follows the leader). LAYER2_SLOTON 0x25 builds the TX slot from the receive slot. The slot is picked by LAYER2_STATUS b31 against the chip slot of the leader's bursts | **[code]** hrc7000_dmr.c:581-588, :629-635, :1261-1264. **[air]** SFR repeat 30.1 and 30.7 ms after the inbound burst, every run, modem-hrc7000.md:255-262 |

- The leader is the time reference, and the follower tracks it. This is the SFR's set-up turned round: the repeater
  keys aligned to its inbound talker.
- **Don't write LAYER2_CONTROL while a link runs.** Every write tried left the receiver without slot sync for about
  1 s. **[air]** modem-hrc7000.md:246-247, gotchas 14.11.
- A receiver restart in the middle of a burst corrupts what it is receiving. **[air]** gotchas 2.10. The link must
  never trigger the driver's restart paths while it is up (section 3.4).

### 3.2 Turnaround on the DM-32

The AT1846S boards drop the PA at the next timeslot interrupt, about 1.3 ms into the following slot (gotchas 3.4,
sfr.md:98-99). The DM-32 times its switching from the RF TX interrupt instead, on the per-burst RF task
(modem-hrc7000.md:537-583):

| Point | Time | Evidence |
|---|---|---|
| Receive stops: FD6818 to TX, LNA off (UHF simplex) | 1.2 ms before our first symbol (VHF 0.8 ms) | **[air]** hardware-dm32.md:848, :896-908 |
| PA select | 0.9 ms before the first symbol (VHF 0.5 ms) | **[air]** hardware-dm32.md:849 |
| PA drive to 0 | 0.3 ms after our last symbol | **[air]** hardware-dm32.md:991 |
| PA select off, back to receive | about 1.1 ms after our last symbol | **[air]** hardware-dm32.md:1451 |
| Peer's first symbol | about 2.5 ms after our last symbol | **[doc]** (slot geometry) |

The margins, worked out from those figures **[assumed]**:

- **TX to RX:** the receiver is back about 1.4 ms before the peer's first symbol. The FD6818's settling time after
  a TX-off on the same frequency is not measured.
- **RX to TX:** receive stops about 1.3 ms after the peer's last symbol, the same figure as the AT1846S.

Measured effect, from the SFR repeater role on the DM-32 with the switch at 1.2 ms: 5 of 6 calls passed, 54-72 of 72
inbound voice frames decoded, and 5-23 bit errors per call in the inbound frame just before our burst. **[air]**
hardware-dm32.md:902-907. Earlier (2026-10-19, before the switch fixes), 212 of 216 repeated voice frames needed
Golay corrections. **[air]** hardware-dm32.md:1145-1151, gotchas 14.13. So bursts heard between our own come with
**bit errors at the edges**, and the framing must expect that (section 4.3).

### 3.3 Long sessions: drift

- The datasheet and the bench say the TX slot phase is **latched** when the TX slot sync is (re)acquired. It is not
  continuously derived from the receiver. **[air]** modem-hrc7000.md:237-240 (shown in 0xC4 through a repeater).
- If the follower's TX slot is latched at the SLOTON 0x25 strobe, it drifts against the leader by the crystals'
  difference. At 2-5 ppm that is 0.12-0.30 ms a minute. The burst guard is about 1.25 ms each side and the switch
  margins are about 1.3 ms, so the follower could reach the leader's switch window in 4-10 minutes. **[est]**
- The leader's receive edges follow the follower (0xCB). That helps the leader hear the follower, but it doesn't
  stop the follower's burst from moving into the leader's TX switch.
- Calls through an SFR last seconds to minutes, and nothing so far shows the phase over a longer time.
- Candidate fixes, to try in Stage 0 in this order:
  1. Measure first: maybe the passive receiver drags the built TX slot along.
  2. Follower in 0xC4 (TX slots follow the receiver) set at its receive restart, as the repeater path does
     (modem-hrc7000.md:207-216). That path is proven only with a CACH. Without one it is **[assumed]**.
  3. A planned re-align: the follower leaves one slot empty (`DMR_BURST_EMPTY`), unkeys, and keys aligned again.
     This costs about 2-3 frames every few minutes.

### 3.4 Link set-up, keep-alive, loss and teardown

| Phase | What happens |
|---|---|
| Idle | Both radios on the TDD channel in plain DMR receive (chip layer 2, CC filter). The chip does the work: no soft modem, about 0 % CPU **[est]** |
| Connect | A has traffic or the user connects. A checks the channel (polite: no burst taken in the last 360 ms, hrc7000_dmr.c:1224-1229), keys own timing on TS1 and sends CONNECT control bursts (both callsigns, link parameters) every frame for up to 2 s |
| Accept | B hears a CONNECT for itself (or for "any", if it takes incoming links), keys aligned on TS2 (impolite) and sends ACCEPT. A hears ACCEPT on TS2: the link is up. Set-up takes 2-4 frames (120-240 ms) when B is listening **[est]** |
| Up | Every frame carries a burst in each direction: data, or an idle burst with the acknowledgements and a status (section 4.7) |
| Fading | No good burst from the peer for 1 s: the link is "fading" in the UI. Both keep sending (the leader is the clock) |
| Lost | No good burst for 5 s. The follower stops (`tx_end`) and goes back to receive. The leader keeps sending CONNECT (re-sync) on its own timing for 10 s, and the follower keys aligned again as soon as it hears one. After that the leader stops too and reports "link lost" |
| Idle hold | No user data for the idle hold (a setting, default 30 s): the leader sends DISC three times and both stop keying. The next frame from either side sets the link up again, with that side as leader. AX.25 above doesn't notice beyond a short delay |
| Disconnect | DISC three times, the peer's DISC-ACK, both unkey |
| Clash | Both start at once (two leaders on TS1): each hears no ACCEPT. Random back-off of 0.5-2 s, then a polite retry |

- The driver ends a data transmission when its queue runs dry (TXS_DRAIN, hrc7000_dmr.c:672-676). **[code]** A link
  must never let that happen: section 5.3 adds an idle fill.
- The driver's receive recovery (restarts after 390 ms or 600 ms without a usable burst, modem-hrc7000.md:676-678)
  runs only when the radio isn't transmitting (`rx_resync` is called from `rx_tick` and from the idle poll,
  hrc7000_dmr.c:747-757, :1158-1160). **[code]** Whether the chip finds the leader again by itself while the follower
  is still keyed is **[assumed]**. The "Lost" rule above avoids relying on it.

## 4. Framing (question 3)

### 4.1 The burst

24 bytes = one **RS(24,20) codeword over GF(256)**: 20 bytes in, 4 parity bytes, corrects any 2 bad bytes.

```
| hdr (2) | stream data (18) | RS parity (4) |
```

The RS code is IL2P's own: `il2p_rs_encode` / `il2p_rs_decode` (src/pkt/il2p.h:65-66, generic over 2-16 roots,
shortened blocks, tables in flash). **[code]** No new FEC code. The decoder has no erasure input today.

### 4.2 FEC choices

| FEC | Net bytes | Corrects | CPU | Verdict |
|---|---|---|---|---|
| **RS(24,20), our own** | 20 | 2 bad bytes anywhere | about 1-3 k instructions a burst **[est]** | **Chosen**: byte errors suit 4FSK (one symbol = 2 bits in one byte), and the code exists |
| RS(24,18) | 18 | 3 bytes | similar | The fallback if Stage 0 shows bursts with 3 bad bytes |
| DMR BPTC via the chip's rate 1/2 | 12 | about 1 bit per row/column of the 13x15 product (more with iteration) | 0 (hardware) | **Robust mode** for weak links (1.33 kbit/s net) and for link control bursts |
| Convolutional r=1/2 K=5 (core/fec) | 12 | strong on random errors | Viterbi on 96 bits a burst: several k cycles, still small | Same rate as BPTC, which costs nothing; not worth it |
| BPTC in software on rate 1 | 12 | as BPTC | software | No gain over the chip's |

### 4.3 Interleaving

- The bit errors seen in the SFR sit at the burst's ends: the first frame after our own burst, and the end of the
  burst before our key-up (sfr.md:229, hardware-dm32.md:902-907). **[air]**
- RS corrects bytes, so the aim is to keep each edge's errors within as few bytes as possible. **Don't spread them.**
  A bit interleaver would turn 1 bad region into many bad bytes.
- What matters is which of the 24 bytes the chip puts at the burst's ends. The rate 1 layout of the 196 info bits
  around the sync is not documented here, so **Stage 0 maps it** (send known bytes, read the receive tap).
- If the edge bytes turn out to be the worst, put **the parity and the less critical bytes there** (RS treats every
  position the same, so this costs nothing). Keep the header mid-burst.

### 4.4 Header (2 bytes)

| Bits | Field | Meaning |
|---|---|---|
| 15 | D | direction: 0 leader, 1 follower (echo and polarity check besides the sync) |
| 14 | C | 1 = the 18 bytes are a control message (CONNECT, ACCEPT, DISC, DISC-ACK, ID, STATUS) |
| 13-9 | LEN | stream bytes valid in this burst, 0-18. 0 = an idle burst (acks only) |
| 8-6 | NS | this burst's sequence number, mod 8 |
| 5-3 | NR | the next burst expected from the peer (cumulative ack), mod 8 |
| 2-0 | SACK | received flags for NR+1, NR+2, NR+3 |

- **Selective repeat, window 4, mod 8.** The round trip is 3 frames (section 1), so a window of 3 keeps the pipe
  full, and 4 covers one frame of task jitter. Mod 8 allows a selective-repeat window of up to 4.
- Idle, control and retransmitted bursts carry the freshest NR and SACK, so acks never wait.
- A control burst keeps NS out of the data sequence (C = 1 bursts aren't numbered: they repeat until answered).

### 4.5 Stream and fragmentation

- The 18-byte fields form a **reliable byte stream**. AX.25 frames go into it back to back:
  `len (2 bytes) | AX.25 frame | FCS (2 bytes, the AX.25 CRC)`.
- One frame can span many bursts, and one burst can hold the end of one frame and the start of the next. Nothing is
  padded except the last burst before the queue runs empty.
- Frames up to the link's limit pass: AX25_LINK_FRAME_MAX is 286 bytes (src/pkt/ax25_link.h:29). Take KISS frames up
  to about 330 bytes, so a host's PACLEN 256 with digipeaters fits. **[code]**
- The FCS is an end-to-end check over RS miscorrection, which is rare but possible at t = 2. A frame that fails it
  is dropped, and AX.25's own retry recovers it.

### 4.6 ARQ details

- The sender holds up to 4 unacknowledged bursts (20 bytes each, plain).
- A burst is resent when NR/SACK show it missing and 3 frames have passed since it went out (the round trip).
- The receiver delivers in order and holds up to 3 bursts that arrive early.
- **Queue as late as possible.** The driver arms a burst at the tick 30 ms before its slot. The owner keeps one
  burst queued, and builds the next one when the peer's burst is decoded (about 30 ms before the arming tick), so
  it carries the newest ack. A 10 ms radio tick is enough for that. **[assumed]**
- The driver queue is 12 deep (hrc7000_dmr.h:69). **[code]** The link uses 1-2 entries.

### 4.7 Idle fill

- With no data, each side sends an idle burst every frame: header with LEN 0, then a 18-byte status (the last 1 s's
  good-burst count, RS corrections, the chip's sync and FSK error counts from RECV_INFO_COUNT (modem-hrc7000.md:66),
  TX power level). So each side learns how well the peer hears it, free.
- Every 10 minutes, and at set-up and teardown, a control burst carries both callsigns in ASCII (identification,
  section 6).
- An idle burst is a real burst, not `DMR_BURST_EMPTY`. An empty slot is right for an SFR's gap (gotchas 14.4), but in
  TDD the peer needs the burst to keep its timing and to get the acks.

### 4.8 Throughput and latency

| Item | Value |
|---|---|
| Raw (rate 1) | 24 B / 60 ms = 3,200 bit/s each way |
| After RS(24,20) | 20 B = 2,667 bit/s |
| After the header | **18 B = 2,400 bit/s each way (300 B/s), 4,800 bit/s both ways together** |
| AX.25 I frame, PACLEN 128 (our link's limit): 128 + 16 addresses + control, PID + len + FCS = 150 B | 8.3 bursts, 0.50 s: **2.05 kbit/s of information each way** |
| AX.25 I frame, PACLEN 256 (a host's): 278 B | 15.4 bursts, 0.93 s: 2.2 kbit/s |
| With burst loss p | about x (1 - p) (selective repeat) |
| Robust mode (rate 1/2 BPTC, 12 B - 2 header) | 10 B = 1,333 bit/s each way |
| One-way latency, short frame (an RR: 21 B in the stream, 2 bursts) | 0-60 ms wait + 2 x 60 ms: **90-180 ms** |
| A typed line (about 50 B, 4 bursts) | about 250-330 ms |
| A lost burst | resent 180 ms later (+60 ms if one frame of jitter) |
| Link set-up from idle | 120-240 ms **[est]** |

Against today's 9600CI (half duplex, IL2P), estimated from its frame sizes, TXDELAY and CSMA settings **[est]**:

| Case | 9600CI | TDD |
|---|---|---|
| One-way bulk, MAXFRAME 4 x 128 B, TXDELAY 300 ms | about 1.4-1.5 s per 512 B: 2.8 kbit/s | 2.0 s per 512 B: 2.05 kbit/s, and the reverse direction is free at the same time |
| The same, TXDELAY 50 ms | about 0.95 s: 4.3 kbit/s | unchanged |
| Interactive exchange (a line out, an answer back) | 2 x (TXDELAY + CSMA + frame): about 0.5-1 s, plus waits for the channel | about 0.3-0.6 s, no waiting for the channel |
| Collisions, hidden stations | possible (CSMA, docs/CONNECTED-PACKET-PLAN.md 0038) | none between the pair |
| CPU listening | 28 % (soft modem) | about 1 % |

So TDD is the better link for a terminal, mail, and two-way node traffic. It is not a faster pipe for one-way
files. An asymmetric mode could narrow that gap (section 7, Stage 4).

## 5. Integration (question 4)

### 5.1 Where it fits

- A new packet mode, **"TDD"** (short name, e.g. `2400TD`), on PACKET channels. PACKET channels already route
  KISS and the connected-mode link to the channel's mode (docs/CONNECTED-PACKET-PLAN.md phase 1, patch 0017).
- Not reachable by NinoTNC's SETHW numbers, and no other station but our firmware speaks it.
- A TDD channel runs **no air session and no soft modem**. It runs the HR_C7000's own DMR layer 2 receive instead,
  the opposite of 9600CI and 4800GI, which halt the slot engine (src/pkt/pkt_air.c path, PLAN.md "Paths").

### 5.2 The owner in the radio core

Reuse the **SFR repeater role's pattern**, which already takes the modem from the call stack and keeps the
transmitter armed for per-burst keying:

- `sfr_rpt_begin()` stops the call stack and the vocoder, starts the runner on `board.dmr`, and arms the keying with
  `key_tx()` on the channel's frequency (build/rf/core/radio/radio_sm.c:2322-2360). **[code]**
- `radio_sfr_start()` starts the modem with `dmr_config_t` {cc, impolite, repeater = false}, `rx_lock_slot(0)`,
  `set_cc_filter()`. Its event callback copies bursts into a queue, and `radio_sfr_poll()` drains it in the radio task
  each tick (build/rf/core/radio/radio_sfr.c:55-136). **[code]** The modem's callback runs in the 2 KB "dmr" task
  (PLAN.md 2026-12-06 stack overflow), so the RS decode and ARQ run in the radio task, not there.

A new `core/radio/radio_tdd.c` (patch) and a portable `src/pkt/tdd_link.c` (framing, RS, ARQ, link state, host
tested) follow the same split.

### 5.3 Driver changes (small)

| Change | Why |
|---|---|
| Idle fill on underrun: an owner-set burst the TX tick arms when the queue is empty, instead of TXS_DRAIN | the link must never end by itself (hrc7000_dmr.c:672-676) |
| A deframe-phase stamp for every burst (µs after the tick), not only for BS sync (`rx_deframe_ms`, hrc7000_dmr.c:556-558) | drift measurement, Stage 0 |
| Optional, if Stage 0 needs it: a follower variant with 0xC4 from the receive restart | section 3.3 |
| Bench only: a tap snapshot while keyed | byte mapping, Stage 0 |

Everything else is in the driver already: `sync_override`, `tx_listen`, `DMR_TIMING_ALIGNED`, `DMR_BURST_EMPTY`,
`tx_fill`, the TX slot events (sfr.md:96). **[code]**

### 5.4 KISS and AX.25

- **The TDD link is a wire between two radios.** Every AX.25 frame queued for the TDD channel goes into the stream.
  Every frame out of the stream goes where a received frame on a PACKET channel goes today: to the radio's
  connected-mode link when it is addressed to it and KISS is off, otherwise to KISS (patch 0017's routing).
- **AX.25 runs over it unchanged.** Any host software works: LinBPQ behind radio B, a terminal behind radio A. The
  radio's own ax25_link connects through it too. That is the first target.
- The TDD layer is already reliable, so AX.25 retries should only happen when the TDD link drops. Keep FRACK at its
  default (4 s, far above the 0.2-1 s TDD delivery time). A later "reliable medium" option could relax T1 and N2 for
  the radio's own link. Not needed for a first version.
- The link comes up on the first frame queued, and the idle hold drops it (section 3.4). An AX.25 link can stay
  connected across TDD idle drops.
- One TDD link per channel. Who answers: any of our radios on the channel and color code, or a configured peer
  callsign (decision 3, section 8).

### 5.5 UI

| Where | What |
|---|---|
| Home strip | mode word PACKET, mode short name `2400TD` |
| Home activity line | "TDD: linked to 2E0SIP-7", "TDD: connecting", "TDD: fading", "TDD: idle"; else today's "Heard X" text |
| Signal | a 0-5 bar from the share of good bursts in the last 2 s, and the peer's view of us from its status bursts |
| LED | follows user data, not the idle bursts: red while our data is sent, green while data arrives. A link that is up but idle keeps the LED dark. (A 50 % keyed carrier would flash it 16 times a second) |
| Terminal / Mail | unchanged: they use ax25_link |
| Packet menu | TDD settings: idle hold, accept incoming, peer callsign (optional) |

### 5.6 Settings and codeplug (ask first)

- A PACKET channel keeps its packet mode in the color code nibble (patch 0017). Values 1-7 and 15 (G3RUH) are taken.
  8-14 are NinoTNC's HF modes, which this radio refuses (src/pkt/pkt_mode.h:25-38). **[code]**
- Choices: (a) use a free value such as 14 for TDD, which costs no layout change but clashes with NinoTNC's
  numbering inside the radio; (b) a new channel field for the TDD mode and its color code. That is a codeplug layout
  change, so the user decides (docs/UPSTREAM-STRATEGY.md guardrails).
- Global settings (idle hold, accept incoming) would grow settings_t. Page 1 is full (CONNECTED-PACKET-PLAN.md
  0035), so this is a layout change too. Ask first.

### 5.7 CPU and RAM

| Cost | Estimate **[est]** |
|---|---|
| Listening (no link) | about 0 %: the chip demodulates; one system interrupt per burst heard |
| Link up, per 60 ms frame | ISRs: 2 timeslot ticks + 1 deframe + 1 RF TX interrupt, a few hundred instructions each. RF task: TX-on and TX-off sequences (existing). Radio task: RS encode (about 80 GF multiplies) + RS decode (96 for the syndromes, more only with errors) + ARQ: about 3-5 k instructions, about 20 k cycles = 0.1 ms. **Total about 1-2 % CPU** |
| Compare | 9600CI listening 28 %, 19200CI 43 % (TODO 14) |
| New RAM | event queue 8 x about 52 B = 420 B (radio_sfr's size), TX window 4 x 20 = 80 B, reorder 3 x 18 = 54 B, frame reassembly 330 B, link state and counters about 150 B: **about 1.0-1.3 KB**. Bench counters extra, behind the bench switch |
| New flash | about 6-10 KB (owner, link, view, UI, strings) |
| Kept, already paid | the HR_C7000 slot engine `hrc7000_dmr_t` (12-deep TX queue, 24-deep event queue: about 2 KB) |

RAM is about 9 KB free, so this fits without removing anything. The RS tables are read from flash (no D-cache). At
this rate that doesn't matter.

### 5.8 Reuse the DMR stack, or a lean path

| Keep (needed) | Bypass (not used by TDD) |
|---|---|
| `drivers/modem/hrc7000/hrc7000_dmr.c`: slot engine, sync, timing, deframe | `core/dmr/call` (the call stack), `dmrData*`, `dmrDataService`, `dmrAirQueue` |
| `hal_dmr_modem_t` interface | the AMBE vocoder and its voice paths |
| the per-burst RF task (`platform/hrc7000/dmr_rfburst.c`) and the board's burst sequences | `core/dmr/fec` (BPTC, soft combining): the chip does the slot type; our RS is IL2P's |
| `platform/hrc7000/dmr_glue.c`'s modem part | the SFR engine and runner logic (`sfr.c`, `sfrRunner.c`): only the pattern is copied |
| the radio core's armed keying (`key_tx`, as hotspot and SFR) | the DMR data services, LRRP, privacy |

- Our build already has `CONFIG_SFR=n` (build.sh). The driver's SFR hooks don't depend on it: hrc7000_dmr.c has no
  `CONFIG_SFR` guard. **[code]**
- **DMR removal:** `dmr_glue.c` is built only with `CONFIG_DMR` (the whole file, dmr_glue.c:20). **[code]** TDD needs the
  slot engine but not the call stack. So the planned DMR split (CONNECTED-PACKET-PLAN.md phase 0 item 3) should keep
  a "modem glue" for TDD: the slot engine and its events, without `core/dmr` and the vocoder. Most of the 26 KB of
  DMR-related RAM and 148 KB of flash would still go. A TDD build keeps the driver's roughly 2 KB of RAM and its
  flash.

## 6. Risks and unknowns (question 5)

| # | Risk or unknown | Mark | How Stage 0 settles it |
|---|---|---|---|
| 1 | **Slot alignment over minutes** with both radios keyed: the follower's TX phase latched at key-up (section 3.3) | **[assumed]** | 30-minute soak, deframe phase logged every second on both sides; follower variants |
| 2 | **Reception in the listen slot**: bit errors at the burst edges after our own switch (1.3-1.4 ms margins) | **[air]** for the SFR, unknown for data bursts | per-byte error map; switch points swept (rf_tx_lead, tx_pre_on) |
| 3 | The chip deframes rate 1 blocks without a data header | **[assumed]** | Stage 0a, first test |
| 4 | The leader hears the follower in its listen slot on own timing (0xCB) | **[doc]** (fix written, result not recorded) | Stage 0b |
| 5 | Rate 1's byte layout in the burst (for edge placement) | unknown | tap snapshot |
| 6 | The HR_C7000 reports its own transmission back as a received burst | unknown (seen on the HR_C6000, gotchas 14.2) | count bursts with our own sync and header D bit |
| 7 | Chip re-acquisition while keyed after a deep fade | **[assumed]** | Stage 0d (leader stops 3 s) |
| 8 | PA heat at 50 % duty for long sessions; no temperature sensor on the DM-32 | unknown; the split TX half ran 5 minutes at 100 % on low power **[air]** modem-hrc7000.md:481 | low power on the bench; an idle hold; a TX limit per session |
| 9 | RSSI reads land in our own TX slot half the time (the 25 ms poll, interrupts off, CONNECTED-PACKET-PLAN 0043) | **[assumed]** | use the burst success rate and RECV_INFO_COUNT as the signal measure instead |
| 10 | Driver behavior on a long continuous transmission (watchdogs, stall checks, radio core time-out) | partly **[code]** | 30-minute soak |
| 11 | A third TDD radio on the same channel and code | design | only one follower answers; others hear both slots busy and stay quiet |

**Regulatory [assumed]:** an amateur data emission with DMR's shape (4FSK, 12.5 kHz, 7K60FXD) on 70 cm is
ordinary. Identification: both callsigns in clear in the set-up, teardown and 10-minute ID control bursts. The AX.25
frames carry callsigns too. The format is published (this document), and nothing is encrypted. The user should
confirm their licence's identification interval and the band plan's view of a 50 % duty duplex data link on
438.800 MHz.

**Interop:** only radios with this firmware. HR_C6000 RadioFoundry boards could follow later. Their driver has the
same hooks (sfr.md:95). Their receive status is unreliable while keyed (gotchas 14.1), which our RS check covers.
They decode only the slot they locked onto (gotchas 14.12), which is all TDD needs. A stock DMR radio on the same
code would see rate 1 data blocks with no header and ignore them **[assumed]**.

## 7. Staged plan (question 6)

### Bench rules (every stage)

- Two DM-32UVs: radio 1 on `/dev/ttyUSB0`, radio 2 on `/dev/ttyUSB1` (debug link: build/rf/tools/rfoundry_debug.py).
  One radio is on a dummy load.
- **438.800 MHz only.** The bench tool refuses any other frequency and sets both radios itself.
- Lowest power unless a test says otherwise.
- The tool always stops both radios on exit (try/finally). A **dead-man timer** in the firmware also stops a bench TDD
  session 30 s after the last host poll, so a crashed script never leaves a radio keyed.
- Flashing: the button-free stub path (`stubtool --rfoundry-enter --write-app`), each radio on its own port.
- Bench code sits behind `CONFIG_PKT_BENCH` (default off, patch 0040's switch). Stage 1 onwards adds a real
  `CONFIG_PKT_TDD`.

### Stage 0: fixed patterns over the existing driver hooks

**Build** (one bench patch):

- `radio_tdd_bench`: the SFR role's start pattern (stop the call stack, start the modem, `rx_lock_slot(0)`, CC
  filter, `key_tx` on 438.800). Roles:
  - leader: `tx_begin(OWN, 1)` + `tx_listen`, rate 1 bursts, `sync_override` TS1;
  - follower: waits for the leader's first burst, then `tx_begin(ALIGNED, 2)` + `tx_listen`, TS2.
- The driver's idle fill and the per-burst deframe phase stamp (section 5.3).
- Payload: magic (1), station (1), frame counter (2), then 20 bytes of PRBS seeded by the counter. The receiver
  regenerates it and counts errors.
- Debug link: op `TDD_BENCH` (start: role, color code, power, pattern [PRBS, all 0x00, all 0xFF, counting bytes],
  follower variant [SLOTON b5, 0xC4], queue depth [1, 2]; stop; tap freeze), and view section `tdd`:

| Key | What |
|---|---|
| `tdd.tx`, `tdd.tx_idle`, `tdd.tx_under` | bursts sent, idle fills armed, driver underruns |
| `tdd.rx`, `tdd.rx_sync[4]`, `tdd.rx_cc_bad`, `tdd.rx_echo` | bursts taken, by sync family; other codes; our own sync or D bit |
| `tdd.rx_miss` | gaps in the peer's frame counter |
| `tdd.rx_bad_bytes[24]` | bad bytes by position (the edge map) |
| `tdd.rx_nbad[4]` | bursts with 0, 1, 2, 3+ bad bytes (what RS(24,20) would fix) |
| `tdd.rx_bits` | bit errors in all |
| `tdd.phase_ring[60]` | each second's min/max deframe phase after the tick (µs): drift |
| `tdd.rx_in_tx[2]` | which slot the chip heard in (the driver's `rx_in_tx`) |
| `tdd.sync_err`, `tdd.fsk_err` | RECV_INFO_COUNT averages |
| `tdd.stalls`, `tdd.rejected`, `tdd.done` | driver stalls, refused starts, unexpected ends |
| `tdd.tap` | the frozen burst: 36 hard bytes and 196 soft values |

- Host tool `tools/tdd_bench.py --a /dev/ttyUSB0 --b /dev/ttyUSB1 --minutes N --power P --variant V --test 0a..0f`.
  It polls both radios every second, stores CSV, and prints pass or fail.
- CPU: the idle-loop rate against a baseline (TODO item 14's method).

**Tests and pass criteria:**

| Test | What | Pass |
|---|---|---|
| 0a one way | leader keyed (TS1, rate 1), follower receives only, 2 min | ≥ 99.9 % of bursts deframed with **no data header**; bit error ratio < 1e-4; sync family TS1 on every burst |
| 0a map | counting-byte and all-0/all-1 patterns, tap frozen | the 24 bytes' positions in the 196 info bits known |
| 0b duplex | follower keys aligned, both directions, 10 min | each direction ≥ 99.5 % of bursts taken; ≥ 99.9 % of taken bursts with ≤ 2 bad bytes; no stall, drain or refused start; `rx_in_tx` only in the listen slot |
| 0c soak | 0b for 30 min, both follower variants | follower phase within ±0.2 ms (one symbol) of its start, or a variant / re-align that keeps it there losing ≤ 1 burst per re-align |
| 0d outage | leader stops sending for 3 s (bench op), then resumes | follower stops within 5 s, re-keys within 1 s of the leader's return; no driver restart in the middle of a burst |
| 0e levels | power L, M, H with the dummy load (strong signals, gotchas 3.18); switch points swept around the defaults | 0b's figures at every level; the best switch points noted |
| 0f cost | CPU during 0b | ≤ 5 % |
| 0g turnaround | TX to RX and RX to TX margins, and the PA ramp in DMR mode, by switch-point sweeps against the edge map and the RF task's stamps (section 8.4); SDR raw IQ with the user's OK | each margin known to ±0.1 ms; the shortest clean ack window recorded for section 8.3 |

**Go / no-go:**

- Go: 0a-0d pass at the bench level.
- 0a fails (no deframe without a header): try data type 7 (rate 1/2) and a data header once at link start; failing
  that, stop: the physical layer route is a different project.
- 0b fails on edge errors beyond 2 bytes: RS(24,18), different switch points, or the robust mode. Stop if bursts
  still fail at more than 1 %.
- 0c fails with no working variant or re-align: stop, or accept a short re-sync every few minutes if 0d shows it is
  cheap.

### Stage 1: a raw duplex pipe

**Build:**

- `src/pkt/tdd_link.c`: burst format, RS(24,20), header, selective repeat (window 4), stream framing, link state
  machine (section 3.4).
- `core/radio/radio_tdd.c`: the owner.
- The driver's idle fill made permanent.
- Host test `tests/test_tdd.c`: two link ends over a slot-accurate fake modem with loss, edge errors, delayed
  events, a dead peer, two leaders at once.
- Debug link: `TDD_LINK up|down`, `TDD_SEND n` (a counted test stream), `TDD_READ`, view `tdd.link_*` (state, role,
  window, resends, corrected bytes, delivery latency min/mean/max).

**Measure:** throughput each way at once, delivery latency, set-up time, recovery after an outage, bytes delivered
wrong, CPU, RAM.

**Pass:**

- ≥ 2.2 kbit/s each way simultaneously (92 % of 2.4).
- 1 hour both ways (about 1 MB each way) with 0 bytes corrupted, lost, duplicated or out of order.
- Set-up ≤ 300 ms from a listening peer.
- Recovery ≤ 1 s after a 3 s outage; "lost" declared ≤ 5 s after the peer is switched off.
- Both radios unkey ≤ idle hold + 1 s after the last data.
- CPU ≤ 5 %, new RAM ≤ 1.5 KB.

### Stage 2: AX.25 over it

**Build:** the TDD channel as a PACKET channel transport: KISS frames both ways and the connected-mode link over it
(section 5.4). Packet mode "TDD" behind `CONFIG_PKT_TDD`, set over the debug link only (the UI comes in Stage 3).

**Measure:**

- KISS: 100 frames of 15-330 bytes into radio 1's port must come out of radio 2's, and the reverse. KISS shares the
  port with the debug link (patch 0010).
- Connected mode: radio 1's link (debug op L2_CONNECT) to radio 2 (L2_ACCEPT): text both ways, a 20 KB transfer, and
  an interactive round trip (a line out, an echo back).
- AX.25 retries and the TDD link's resends, side by side.

**Pass:**

- 100/100 frames byte-identical each way.
- 0 AX.25 retries at the bench level.
- 20 KB at ≥ 1.8 kbit/s of information.
- Interactive round trip median ≤ 400 ms.
- An AX.25 link survives a TDD idle drop and comes back with the next frame.
- Later, with the user's OK: LinBPQ behind radio 2 over KISS (the l2_bpq_air_test.py pattern).

### Stage 3: UI and settings

**Build:** after the user's decisions in section 8:

- the mode on PACKET channels (channel editor, VFO tile, Quick tile);
- Home's TDD line and signal bar, the LED rule;
- the TDD settings rows;
- the codeplug/settings change, if chosen, with its layout test;
- the web CPS editor and CSV fields;
- strings in the .po files (Spanish is out of the image, but still translated: DM32-dstar's rule).

Screenshots go in docs/screens/ (uiSimPkt).

**Pass:**

- uiSim screens reviewed.
- On the radio: connect, terminal and mail over TDD by the keys (the l2_bpq_air_test.py part 5-6 pattern), Home and
  the LED as specified.
- settingsTest and radioCoreTest's flash cut updated.

### Stage 4 (later, optional)

- Soft decisions: if the keyed tap format can be read, mark the weakest bytes as erasures (RS(24,20) then corrects
  up to 4).
- Adaptive robust mode: rate 1/2 when the bad-byte rate climbs.
- **Asymmetric slots:** the side with the data sends in both slots for a few frames and listens one slot in four.
  That gives up to about 4 kbit/s one way. The chip can send in consecutive slots in layer 2 (repeater wake sends
  two CSBKs back to back, modem-hrc7000.md:829-830 **[air]**), but the driver's TX tick alternates slots today.
- HR_C6000 RadioFoundry boards.

## 8. Acks in the gaps between slots, and an asymmetric variant

The user asked whether a simplex link could put its acks in the small gaps between DMR slots. It can't. Plain TDD
already gives simplex data with fast acks, and a software-timed asymmetric link is the route to more one-way
throughput.

### 8.1 Why the inter-slot gap can't carry an ack

In direct mode a 27.5 ms burst sits in a 30 ms slot, so there are about 2.5 ms from one burst's last symbol to the
next burst's first **[doc]**. An ack in that gap needs two switches (RX to TX, then TX to RX) and at least a sync:

| Part | DM-32, DMR burst path | Evidence |
|---|---|---|
| RX to TX: receive stops, FD6818 to TX, LNA off | 1.2 ms before the first symbol (UHF simplex; VHF 0.8 ms) | **[air]** hardware-dm32.md:848 |
| PA up: select at 0.9 ms, boost from 1.5 ms, the -3 dB point 0.15-0.8 ms before the first symbol | inside the 1.2 ms | **[air]** hardware-dm32.md:849, 8.5 tables |
| A 48-bit sync alone (24 symbols at 4800/s) | 5.0 ms | **[doc]** |
| TX to RX: drive to 0 at +0.3 ms, PA select off at +1.1 ms, then the receiver settles | ≥ 1.1 ms after the last symbol; settling not measured | **[air]** hardware-dm32.md:991, :1451 |
| **Shortest ack (no payload)** | **about 7.3 ms + settling**, against a 2.5 ms gap | |

- The DMR path is the fastest switching this radio has. The FM path's ramps are much longer by design, to meet
  EN 300 113's adjacent-channel transient limits: **FM key-up 18 ms, FM key-down 12.3 ms** (hardware-dm32.md:1449-1450,
  `boards/dm32/power_levels.h`) **[air]**. The user's figures on the FM-keyed software-modulator path (a ramp-down of
  8-10 ms and a ramp-up of up to about 20 ms) are of the same order.
- The fast DMR edges already cost spectrum: the DMR burst start reads -13 to -45 dBc of adjacent-channel transient
  power against FM's -52 to -62 dBc (hardware-dm32.md:1463-1470) **[air]**. Squeezing them further would make that
  worse.
- The gap is also where both bursts' own ramps sit (ETSI TS 102 361-1 10.2.3.1.1, the 1.5 ms ramp regions, cited at
  hardware-dm32.md:1456-1457). Its edges are the switch margins of section 3.2 (about 1.3-1.4 ms each).
- In layer 2 the chip only sends whole bursts in its slots. Nothing can be keyed in the gap from the slot engine.

### 8.2 Plain TDD is "simplex data with fast acks"

If only one side has data, TDD already is this: data in slot 1, acks in slot 2. The ack slot needs no extra
turnaround: it is the burst the peer sends anyway.

- **Raw one way: 3.2 kbit/s** in layer 2 (24 bytes per 60 ms), 2.4 kbit/s after RS and the header (section 4.8). The
  3.6 kbit/s figure (216 bits per 60 ms) needs the physical layer mode, which the HR_C7000 can't receive in hardware
  (section 2.2).
- **The ack burst comes 30 ms after the data burst, but it can't yet be about that burst.** The slot engine arms each
  burst at the tick before its slot (section 1). The ack for burst a0 is in b1, which starts 90 ms after a0. The data
  side can resend at a3, 180 ms after a0. That is still far quicker than an AX.25 ack after TXDELAY and CSMA (about
  0.3-0.5 s, section 4.8).
- An ack in the very next slot would need the chip to accept a burst written after the peer's burst was decoded, a
  few ms before its own slot. The driver arms at the tick 30 ms ahead (hrc7000_dmr.c:612-698) **[code]**. Whether a
  later TX RAM write still reaches the air is unknown, and gotchas 2.10 and the air provider's late TX RAM byte (hrc7000_air.c:211-212) show the timing there is
  touchy. A Stage 4 experiment, not part of the plan.

### 8.3 An asymmetric, software-timed variant for bulk transfer

The idea: the side with data sends long blocks, and the other side answers in a short receive window between them.
For example, 200 ms of C4FSK at 9600 bit/s (4800 symbols/s), then a 25-30 ms ack window.

**Cycle, estimated [est]** for a 200 ms data block:

| Part | Fast keying (DMR burst sequences, continuous mode) | FM keying (software modulator, patch 0041) |
|---|---|---|
| Data side key-up | 1.2-1.5 ms | 18 ms ramp (the preamble can run during part of it) |
| Preamble + sync for the peer's soft modem to lock | 10-15 ms (the hat's 6.7 ms floor gave 9/10, docs/TURNAROUND.md) | 10-15 ms |
| Data | 200 ms | 200 ms |
| Data side key-down, then receiver back | 1.1 ms + settling | 12.3 ms, then the receiver; docs/TURNAROUND.md measured the radio listening 20-30 ms after its carrier dropped (FM-path session reopen) |
| Ack: peer keys up, preamble + sync, about 16 bytes (IL2P-like with RS), keys down | 1.2 + 10 + 13 + 1.1: about 25-30 ms | 18 + 10 + 13 + 12.3: about 55 ms |
| Peer's reaction time (decode, then key at a known time) | 0 if the block header gives its length and the peer keys on a schedule; 10-20 ms if it waits for the decode and a 10 ms task tick | the same |
| **Cycle** | **about 245-265 ms** | **about 320-340 ms** |
| **Duty (data time / cycle)** | **about 78-82 %** | **about 60-62 %** |
| **Raw one way** (9600 bit/s x duty) | **about 7.5-7.9 kbit/s** | **about 5.8-6.0 kbit/s** |
| **After IL2P-style RS (about 12 %)** | **about 6.5-7 kbit/s** | **about 5-5.3 kbit/s** |

Longer blocks raise the duty: 500 ms blocks give about 90 % with fast keying. But each lost block costs more, and the
ack latency grows. Compare: TDD 2.4 kbit/s each way, and 9600CI half-duplex AX.25 at about 2.8-4.3 kbit/s (section
4.8).

**What it needs:**

- **Our own switching timing, outside the chip's DMR slot engine.** Two routes:
  1. **The air session's physical layer transmit.** It keys with the DMR burst sequences in continuous mode,
     one key-up per transmission (hardware-dm32.md 17.3) **[air]**. But it is slot-quantized: whole 30 ms slots of
     288 bits, on air about 5 ms after a slot boundary, and the PA drops one slot after the last one
     (hrc7000_air.c:31; modem-hrc7000.md:446-454) **[code]**/**[air]**. So data blocks and ack windows come in 30 ms
     steps: a 7-slot block (210 ms) and a 1-slot ack window. This is close to a TDD with uneven slot shares.
  2. **The FM-keyed software modulator (9600CI's default, patch 0041).** Free timing on the 2 ms timer, but the FM
     path's 18 / 12.3 ms ramps. A fast-ramp option on that path would trade adjacent-channel splatter for duty
     (section 8.1).
- Receive on the soft modem (the tap or the air session) at both ends: about 28 % CPU while listening (TODO item 14),
  against about 1 % for TDD.
- A block ARQ of its own (selective acks of the block's frames), and a schedule both sides share (block length in the
  block's header, so the peer keys its ack at a known time instead of after decoding).

**Risks:**

- The soft modem must lock again in every cycle. The preamble can't shrink much: with the hat's minimum 8-byte
  preamble, C4FSK reception was patchy at some delays (docs/TURNAROUND.md results).
- The receiver's recovery after our own key-down on the FM path (20-30 ms measured, mostly the session reopening)
  and on the DMR sequences (not measured) sets the shortest ack window.
- Fast ramps on the FM path break the ETSI transient figures the current ramps were tuned for.
- The peer's reaction time: decode latency plus the radio task's 10 ms tick. Only a shared schedule, timed from an
  interrupt, keeps the window at 25-30 ms.
- Not DMR-shaped any more, and not an existing radio's mode: our firmware at both ends, as TDD.
- New code on both paths (keying schedule, block ARQ). Bigger than the TDD plan.

**Verdict:** worth a separate plan if one-way bulk speed matters more than latency. It reuses the 9600CI modem, but
the shortest ack window depends on Stage 0's turnaround numbers (8.4). Plain TDD comes first: it is the cheaper
build, and its Stage 0 measures what the asymmetric variant needs.

### 8.4 What Stage 0 must measure for this

How short an ack window can be depends on the real switching in DMR mode on the DM-32. Stage 0 adds test **0g**
(section 7):

- **TX to RX:** after our burst's last symbol, how soon the receiver decodes the peer's burst cleanly. Sweep the
  peer's burst earlier (its `tx_pre_on` and lead) until the first symbols take errors (the `tdd.rx_bad_bytes` edge
  map).
- **RX to TX:** how late our switch can come before the peer's burst end is cut. Sweep our switch point
  (`rf_tx_lead`, the simplex switch time) against the same map.
- **PA ramp:** the RF task's own stamps (`hrc_rfburst_stats_t`: PA-up time after the interrupt, the largest wake,
  late TX-offs; modem-hrc7000.md:579-582). With the user's OK, the SDR bench's raw IQ (`tools/bench/dmr_bench.py`
  check_tx: on-time, ramps, the carrier between bursts) gives the true edges. The hardware page has these for single
  bursts (hardware-dm32.md 8.5) but not for a radio receiving between its own bursts.
- The same sweeps on the FM-keyed path (the 18 / 12.3 ms ramps and the receiver's recovery) only if the asymmetric
  variant goes ahead.

## 9. Decisions for the user

1. Go ahead with Stage 0 (a bench patch and two radios keyed at low power on 438.800 MHz for up to 30 minutes)?
2. The TDD mode in the channel record: a free NinoTNC value (no layout change) or a new field with its own color
   code (layout change)?
3. Who a radio answers: any of our radios on the channel and code, or only a configured peer callsign?
4. The default idle hold (30 s proposed) and a per-session TX limit (for PA heat and the band).
5. Keep the TDD modem glue when DMR is removed (section 5.8)?

## Sources read

- build/rf/docs/spec/sfr.md (sections 2, 3, 4, 6), modem-hrc7000.md (2.1-2.10, 3, 5, 6, 7), gotchas.md (2, 3.4,
  3.6, 3.14, 14), air-interface.md, hardware-dm32.md (8.5, 8.9, 11.4).
- build/rf/drivers/modem/hrc7000/hrc7000_dmr.c (decode, arm, tx_tick, rx_burst, tx_begin, tx_listen, tx_fill),
  hrc7000_dmr.h, hrc7000_air.c (header), hal/hal_dmr_modem.h.
- build/rf/core/radio/radio_sfr.c, radio_sm.c (sfr_rpt_begin, hotspot_arm), core/dmr/sfrRunner.c (calls),
  platform/hrc7000/dmr_glue.c (guards).
- src/pkt/il2p.h, ax25_link.h, pkt_mode.h; build.sh.
- docs/PLAN.md, CONNECTED-PACKET-PLAN.md, UPSTREAM-STRATEGY.md, TODO.md, TURNAROUND.md.
