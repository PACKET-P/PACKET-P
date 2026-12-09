<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# Transmit-to-receive turnaround: the DM-32 against an MMDVM_HS hat (2026-12-06)

How soon the DM-32 (this firmware) hears another station after its own transmission ends, and how soon that station
hears the DM-32 after it transmits. Tested against an **MMDVM_HS hat** (ADF7021, on an RP2350-PiZero USB bridge)
running the PACKET-HS-7021 KISS IL2P firmware, which has a `CTURN` command for these tests. The test script is PACKET-HS-7021's
`tools/turnaround.py`; the hat's commands are in PACKET-HS-7021 `docs/KISS.md`. Results are also in docs/PLAN.md (status
log).

## Bench

| Item | Setting |
|---|---|
| Frequency | 438.800 MHz simplex, both stations |
| Distance | a few metres, indoors |
| DM-32 firmware | this repo, patches 0001-0014 and the src/pkt/pkt_air.c 2-level preamble fix, diagnostics build (`./build.sh CONFIG_AIR_RAW=y`): `build/gfsk/rfoundry_dm32_packet_gfsk.bin`, sha256 `2820ca11212622db...` |
| DM-32 settings | FM channel 5 on 438.800, power 1 W (APRS power follows the radio's level), APRS level 50, TXDELAY 300 ms unless stated, modem set per test with `modem_tmp` (until restart), saved modem C4FSK |
| Other station | MMDVM_HS hat, PACKET-HS-7021 KISS IL2P firmware 0.2.0 (`MMDVM_HS-IL2P 0.2.0 ADF7021 14.7456`), with CTURN: PACKET-HS-7021 `out/mmdvm_hs_kiss.bin`, sha256 `add2a1d1c1fd761c...` |
| Hat settings | `CPOWER 5`, `CDEV4 2500`, `CDEVG 1200`, `COFFSET 0`, `CCSQL 0` (carrier sense follows the noise floor), `CRSSI 1`, persistence 63, slot 10, TXTAIL 10 ms; TXDELAY per test (below) |
| Hat path | RP2350-PiZero bridge, KISS on /dev/ttyACM0 at 57600, control on /dev/ttyACM1 |
| Radio path | debug link on /dev/ttyUSB0 (`build/rf/tools/rfoundry_debug.py`) |
| Noise floor | the hat read about -88 dBm; the radio's carrier about -47 dBm at the hat |

## Test 1: the DM-32's receiver after the DM-32 transmits

PACKET-HS-7021 `tools/turnaround.py radio [--mode c4fsk|gfsk] [--n 10] [--delays ...] [--hat-txdelay N]`

Each frame:
1. The hat is armed with `CTURN KEY <delay>`, then a UI frame is queued on it (the queue is held while armed).
2. The radio sends an APRS status frame (debug link `aprs_status`): about 507 ms on air for C4FSK and 567 ms for
   GFSK, at TXDELAY 300 ms.
3. The hat watches its RSSI every millisecond. Carrier on: 20 dB over the noise floor for 20 ms in a row. Carrier off:
   under 10 dB for 3 ms in a row, timed from the first low reading.
4. After `<delay>` ms the hat sends its frame at once, with no carrier sense. `CTURN` reports `off_to_key` (always equal
   to the delay in these runs, 2 ms at delay 0) and `on_ms`, the radio's carrier length, as a check that it triggered
   on the radio and not on noise.
5. The radio's `aprs.rx_frames` is read before and after: one more means the radio heard the hat's frame.

Hat preamble: `--hat-txdelay 0` is the hat's floor of 8 bytes (6.7 ms at C4FSK's 9600 bit/s, 13.3 ms at GFSK's
4800). `--hat-txdelay 5` is 50 ms. 10 frames per delay.

## Test 2: the hat's receiver after the hat transmits (the other station's turnaround)

PACKET-HS-7021 `tools/turnaround.py hat [--mode c4fsk|gfsk] [--n 5] [--tx-ms 30]`

Each run:
1. The radio's TXDELAY is set to its maximum, 100 (1 s), and it sends a status frame: a second of alternating
   preamble on air.
2. The hat, armed with `CTURN RX 30`, waits for the carrier (same thresholds as above), then 100 ms, then transmits
   its deviation test pattern for 30 ms.
3. From the first bit the hat's demodulator clocks out after its transmitter goes off, the hat captures 4096 raw bits
   (`CCAP GET`).
4. The script finds the first bit from which the stream repeats the preamble's pattern (period 4 bits, not constant)
   for 64 bits. That bit index divided by the bit rate (9600 C4FSK, 4800 GFSK) is the receiver's recovery time:
   synthesizer back on the receive frequency, AFC and clock recovery.

The radio's TXDELAY goes back to 30 (300 ms) afterwards.

## Results

Test 1, frames heard by the radio out of 10:

| Delay after the radio's carrier drops | GFSK, hat floor | GFSK, hat 50 ms | C4FSK, hat floor | C4FSK, hat 50 ms |
|---|---|---|---|---|
| 1000 ms | | | 10 | |
| 500 ms | | | 10 | 10 |
| 300 ms | | | 6 | |
| 200 ms | 10 | 10 | 5-6 | 10 |
| 150 ms | | | 9 | 10 |
| 100 ms | 10 | 10 | 5 | 10 |
| 70 ms | 10 | 10 | 9 | 10 |
| 50 ms | 3-7 | 10 | 9 | 10 |
| 40 ms | 1-2 | 10 | 1 | |
| 30 ms | 0-1 | 10 | 0 | 10 |
| 20 ms | 0 | 9 | 0 | |
| 10 ms | 0 | 2 | 0 | |

Where a cell has a range, the test ran twice (before and after the preamble fix). The radio is listening about
20-30 ms after its carrier drops. With the hat's minimum preamble it needs longer to lock; for C4FSK the losses at
100-300 ms vanish with a 50 ms preamble, which points at the soft modem (no known gain on the DM-32) re-acquiring the
signal's level after its session reopens. Any TXDELAY of 50 ms or more works.

Test 2, the hat's receiver after its own 30 ms transmission: C4FSK 0.3-0.4 ms (5 of 5); GFSK about 1 ms (3 of 5),
6 ms and 23 ms in the other two.

## What it found

The DM-32 sent the C4FSK preamble byte 0x77 as GFSK data bits, so its GFSK preamble was - + + + - + + + rather than
alternating (the hat's capture showed 0111 0111). Fixed in src/pkt/pkt_air.c (0x55 for 2-level), with a test in
tests/test_air.c. After the fix the hat captures clean 0101 alternation, and both modes still pass 10/10 each
way.

## Caveats

- One bench, one DM-32 and one MMDVM_HS hat, a few metres apart: strong signals. Weak-signal turnaround may differ.
- The hat's carrier timing has 1 ms resolution, plus up to 3 ms to confirm the carrier has gone.
- The hat's own key-up (ADF7021 set to transmit, synthesizer settling) is inside its preamble, not measured
  separately. Likewise the radio's key-up is hidden in its provider's fixed 2-slot (about 45 ms) lead.

## The radio's TXDELAY on a packet channel (2026-12-09, build p79)

Radio 1 against the hat (hat 0.2.6), one connected session with the RP2350 node per mode and setting: 10 command /
reply round trips, about 13 frames from the radio and 23 from the hat. "Hat decoded" counts the radio's frames the
node received.

| TXDELAY | 9600GI | 9600G | 19200CI | 4800GI | 9600CI |
|---|---|---|---|---|---|
| 300 ms | 13/13 | 13/13 | 14/14 | 13/13 | 13/13 |
| 150 ms | 13/13 | 15/15 | 13/13 | 13/13 | 14/14 |
| 100 ms | 13/13 | 13/13 | 13/13 | 13/13 | 13/13 |
| 70 ms | 14/14 | 13/13 | 13/13 | 14/14 | 14/14 |
| 50 ms | 16/16, 1 link retry | 13/13 | 14/14 | 15/15 | 16/16, the hat sent 27 |

All 10 replies came back in every session; the radio decoded every hat frame (the 2-4 bad frames per 9600G session
are there at every setting, a receive matter). At 70 ms and above no session had a retry or extra traffic; at 50 ms
two sessions needed a few more frames, though the hat decoded each one. In the eye recordings a 300 ms setting gave
about 263 ms of measurable preamble after the radio's key-up ramp, so 100 ms leaves about 60 ms.

The packet-channel default (`APRS_PKT_TXDELAY_DEFAULT`, patch 0019) is now 100 ms, down from 300: a 19200CI connect
frame goes from about 270 ms on air to about 70 ms. APRS keeps its own 300 ms (`APRS_TXDELAY_DEFAULT`), for receivers
with an ordinary FM squelch. The FM-path modes (1200A, 1200AI, 3600QI) share the packet setting but couldn't be
tested here (the hat can't receive them): a peer with a slow squelch may want it raised in the Packet menu. A saved
setting is kept across the upgrade, so a radio already set to 300 ms stays there until changed.
