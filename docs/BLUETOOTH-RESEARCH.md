# DM-36 Bluetooth: research notes

What we found out about the DM-36's Bluetooth module while adding KISS and the terminal over Bluetooth, and what we
learned looking at replacing its firmware. [BLUETOOTH.md](BLUETOOTH.md) covers what PACKET/P uses and how; this page is
the investigation: the chip, its vendor protocol, what is safe to send it, and the recovery paths a firmware change
would need. Research done 2026-12-18 and 19 on one DM-36, from Windows, with the stock firmware DM36.NRFB.01.020 for
reference.

## Summary

- The module is Baofeng's **ET25SE**, built on a **JieLi** (珠海杰理) dual-mode Bluetooth SoC. The exact chip isn't
  known yet; an **AC695N** (JieLi's BR23 family) fits everything we've seen, and Baofeng reportedly uses it in
  similar radios.
- It runs Baofeng's firmware (`ET25_BFDZ_V1004`) on JieLi's SDK: Baofeng's AT command set on a UART to the radio, plus
  JieLi's standard services, including **RCSP**, JieLi's app and update protocol.
- KISS and the terminal work over **BLE** through Baofeng's serial service (`ffe1`). Classic **SPP** works too, but
  fails some 15-23 s into a connection from Windows.
- The **BLE KISS API** (aprs.fi, Mobilinkd) can't be offered with this firmware: its services are fixed and no AT
  command changes them. Replacing the module's firmware is the only route.
- We can **authenticate to RCSP** and query the module. It reports **one firmware copy** (no fallback bank): an update
  first writes JieLi's OTA loader over the application. A failed update can leave the module without working
  firmware, so nothing has been flashed.
- The recovery path for a firmware change is the chip's **USB download mode** (in mask ROM) through the module's
  D+/D- pads. That needs the radio opened. The module doesn't answer JieLi's **UART key** on the two lines it shares
  with the radio.

## The module

| | |
|---|---|
| Module | Baofeng "ET25SE", shielded, in the radio (FCC ID 2AJGM-DM36 internal photos, per RadioFoundry issue #452) |
| Firmware | `+VER:ET25_BFDZ_V1004` |
| Link to the radio | UART3 (PTA13 from the module, PTA14 to it), 115200 8N1; supply on PTB16 (BLUETOOTH.md) |
| Radios | BLE and BR/EDR (classic) |
| BLE advert | name `ET25SE_BLE_` and part of the address; service `0xAF3F`; scan response with manufacturer data, company `0x05D6`, `08 00` then ASCII `JLAISDK` |
| BLE services | `ffe1` (Baofeng's serial: write `ffe3`, notify `ffe2`, read `ffe4`), `ae00` (JieLi RCSP: write `ae01`, notify `ae02`), `d92cdaa6-…` (unknown, perhaps Baofeng's app), `1800` |
| Classic | its own address and name `ET25SE_` and part of the address; class of device 0x40020C (phone, telephony); RFCOMM services after pairing: 0x1101 SPP, 0x111F hands-free audio gateway, `fe010000-1234-5678-abcd-00805f9b34fb` (JieLi RCSP over SPP) |

### Why JieLi

- `ae00`/`ae01`/`ae02` are the BLE service and characteristics JieLi's own SDK documents for RCSP (iOS-JL_Bluetooth
  docs: "服务号 AE00, 写 AE01, 读 AE02").
- `fe010000-1234-5678-abcd-00805f9b34fb` is the custom SPP UUID in JieLi's OTA SDK (`UUID_DEFAULT_CUSTOM`,
  Android-JL_OTA).
- `JLAISDK` in the advert is the scan filter JieLi's app uses to find RCSP devices.
- RCSP authentication with JieLi's algorithm and default key works (below).
- RadioFoundry issue #452, from the FCC filing: "a shielded module marked `ET25SE` with a Jieli chip".

### Which chip

Not identified: nothing the module answers names the part. What it does report fits JieLi's generic Bluetooth
("BT_MATE") RCSP code, the code in the public AC63 SDK, which covers AC635N (BR23), AC636N (BR25) and others, and
says it's compatible with the AC69 series. The attribute order of its target info differs slightly from that public
release, so Baofeng's build is a different version. A dual-mode audio part with hands-free and SPP rules out JieLi's
BLE-only chips (AC632N, AC630N). Likely families: AC692N to AC697N and AC70xN, with the **AC695N (BR23)** the best
guess. The chip marking under the module's shield would settle it.

## The AT commands

Baofeng's firmware answers AT lines on the UART (BLUETOOTH.md has the ones PACKET/P uses and their replies).
`AT+HELP?` lists: VER, URATE, SCAN, DISC, CONN, LESCAN, LEDISC, LENAME, DNAME, AGHF, AUDIO, SPKGAIN, MICGAIN,
SPKEN, MICEN, PIN, AUTOCONN, Z, HELP, ADATA, DATA, TALK, HFDISCOVER, LANG, TONE, NSAGGRESS, NSSUPPRESS, PTTBATT,
PTTNAME, UPGRADE, LASTNO, HFHANGUP, HFANSWER, HFMICGAIN, HFBVRA, HFVGSM, HFPLAY, HFSTOP, HFPAUSE, HFNEXT, HFPREV,
HFFAST, HFREWIND, HFVOLUP. An unknown command answers `+ERR:7`.

- No command sets a UUID, a service or a characteristic (`AT+UUID?`, `AT+SUUID?`, `AT+LEUUID?`, `AT+SERVICE?`,
  `AT+GATT?` and others: `+ERR:7`).
- Not tried, as they may change the module for good: `URATE` (its baud rate), `Z` (perhaps a factory reset),
  `UPGRADE`.
- `UPGRADE` is most likely JieLi's UART update: the module reads an update file from the host by offset
  (`apps/common/update/uart_update.c` in the AC63 SDK: start, read, end, length, keep-alive). It can't read the
  module's flash back. The stock radio firmware never sends it.
- The stock radio firmware's only `AT+ADATA=01` sends a single CR.

## Classic SPP

SPP works only after the module has run a classic scan (`AT+SCAN=1`): before one it takes no classic connections. The
driver sends one at each power-up. Data: `+ADATA:00,<len>` in, `AT+ADATA=01,<len>` out (BLUETOOTH.md).

From Windows it isn't dependable:

- A fresh pairing's connection ends about 23 s in: Windows drops it ("aborted by the software in your host
  machine"), presumably setting the module up as the phone its class of device says it is.
- With the pairing kept, the module refuses every send with `+ERR:4` from 10-20 s into a connection, while the
  peer's writes still arrive. Traffic from either side every few seconds didn't prevent it.

KISS over SPP with steady traffic passed on air. Not tried from a phone. Issue #36 tracks whether to keep classic on.

## The BLE KISS API

The open BLE KISS API ([hessu/aprs-specs BLE-KISS-API.md](https://github.com/hessu/aprs-specs/blob/master/BLE-KISS-API.md))
has the TNC advertise service `00000001-ba2a-46c9-ae49-01b0961f68bb` (write `…0002`, notify `…0003`). aprs.fi on iOS
finds TNCs by it. The module's services are fixed in its firmware, so it can't offer it. The data on `ffe1` is the
same KISS, so only the service and its UUIDs are missing: firmware of our own for the module could add them.

## RCSP

JieLi's Remote Control System Protocol: the module's app and update channel, on BLE `ae00` (write `ae01`, notify
`ae02`) or the custom SPP UUID. The facts below come from JieLi's Apache-2.0 sources (Android-JL_OTA's `jl_bt_ota`
library, read as data: class constants and the native library's disassembly; fw-AC63_BT_SDK) and were checked on the
module.

### Authentication

Raw bytes (no RCSP frame), right after connecting:

| Step | Direction | Bytes |
|---|---|---|
| 1 | app → module | `00` + 16 random bytes |
| 2 | module → app | `01` + E1(RAND); the app checks it |
| 3 | app → module | `02` `pass` |
| 4 | module → app | `00` + 16 random bytes |
| 5 | app → module | `01` + E1(its RAND) |
| 6 | module → app | `02` `pass` |

E1 is Bluetooth's authentication function E1 (SAFER+ Ar and Ar', Core spec Vol 2 Part H 6) with JieLi's library
defaults: key `06775f87918dd423005df1d8cf0c142b`, address input `11 22 33 33 22 11`; the 16-byte result is
SRES || ACO. [tools/jieli/e1.py](../tools/jieli/e1.py) is our implementation, written from the specification;
`e1.py --test` checks it against an answer the module gave. Until a client authenticates, the module ignores RCSP
commands.

### Frames

`FE DC BA` · flags · opcode · length (2 bytes, big-endian: the sequence byte and the parameters) · sequence ·
parameters · `EF`. Flags `C0`: a command that wants a response; responses have `00`, a status byte (0 = success),
then the sequence. JieLi's own "reset auth flag" frame is `FEDCBAC00600020001EF`.

### Opcodes

From the library's `Command` class: 1 data, 2 GET_TARGET_FEATURE_MAP, 3 GET_TARGET_INFO, 6 disconnect classic, 11
switch device, 0xC2-0xC4 advert settings, 0xD1 MTU, 0xD4 GET_DEV_MD5, 0xE1-0xE8 the update (0xE1 file info offset,
0xE2 inquire whether it can update, 0xE3 enter update mode, 0xE4 exit, 0xE5 send block, 0xE6 refresh status, 0xE7
reboot, 0xE8 content size), 0xF0 custom, 0xFF extra custom.

**Safe:** 2, 3, 0xD4: they only read. [tools/jieli/rcsp.py](../tools/jieli/rcsp.py) authenticates and sends these
and nothing else.

**Never send 0xE2 to this module.** In the AC63 SDK the "can it update?" handler always answers yes (its real check
is compiled out), and on a single-bank device it then starts the OTA loader download (`MSG_JL_LOADER_DOWNLOAD_START`
→ `rcsp_update_loader_download_init`), the first step of rewriting the flash. 0xE1 only returns two constants and
sets a RAM flag, but tells us nothing.

### What the module reports

GET_TARGET_INFO (mask `FFFFFFFF`, platform 0), attribute types from `JL_rcsp_protocol.h`:

| Type | Attribute | Value | Meaning |
|---|---|---|---|
| 0x00 | protocol version | 0x20 | |
| 0x01 | system info | 00 00 00 67 | |
| 0x11 | BLE address | 00 + its BLE address | |
| 0x02 | classic address | its classic address, 0x0E, 0x00 | profiles 0x0E, not connected |
| 0x04 | function info | mask 0x0000004E, current 0 | |
| 0x05 | device version | 0 | |
| 0x07 | U-boot version | 0x1C7A | |
| **0x08** | **double partition** | **00 01** | **one firmware copy; the OTA loader must be downloaded first** |
| 0x09 | update status | 0 | not mid-update |
| 0x0A | VID/PID | 0 | not set |
| 0x06 | SDK type | 1 | "BT_MATE" (0 would be the AI SDK) |
| 0x0D | max MTU | 0x0080 / 0x021C | send 128, receive 540 |
| 0x13 | MD5 support | 1 | yet GET_DEV_MD5 returns no data |

GET_TARGET_FEATURE_MAP returns an empty map.

## Replacing the module's firmware

The goal: firmware of our own for the module, with a BLE KISS API service, so aprs.fi and other BLE KISS apps work
with the radio. Rule (user, 2026-12-19): flash it only with reasonable confidence in a recovery path.

What we know:

- **Building:** with JieLi's SDK for the exact chip (the AC63 SDK on GitHub, Apache-2.0, or the AC695N SDK, for which
  there are community mirrors), packaged with JieLi's stock OTA loader for that chip. Our firmware would also replace
  Baofeng's AT layer, so the radio side (src/pkt/pkt_bt.c) would follow whatever it speaks.
- **No way back to stock without a dump:** there's no read command over RCSP or AT, and Baofeng's module firmware
  isn't published. A full flash dump first is what makes stock recoverable.
- **Over the air (RCSP update) has no safety net:** the loader is written over the application, so an interrupted or
  wrong update can leave the module with no application, perhaps no working loader.

### Recovery: the USB download mode

JieLi chips have a USB download mode ("UBOOT") in mask ROM, which no flash write can damage
([kagaimiq/jielie](https://github.com/kagaimiq/jielie), isp/usb). A host sends a key (`0x16EF`) on D+/D- at power-up
(JieLi's "USB updater" dongle does this, or a small microcontroller); a chip that can't boot from its flash enters it
by itself. [kagaimiq/jl-uboot-tool](https://github.com/kagaimiq/jl-uboot-tool) then reads, writes and erases the
flash; BR23 (AC695N/AC635N) is listed as working. It needs the module's USB pads, which means opening the radio.

The safe order:

1. Open the radio: read the chip marking, find the module's D+/D- pads.
2. Wire them to a PC through a key sender; dump the whole flash twice and compare. That dump restores stock.
3. Build and test our firmware on a JieLi development board with the same chip first.
4. Only then the radio's module, with the dump as the way back.

### Tried: the UART key

Some JieLi ROMs also have a UART loader, entered with a "UART_KEY" (`0x68AF` as long and short pulses, about 1 ms a
bit, usually on PB5; [kagaimiq/jielie](https://github.com/kagaimiq/jielie) isp/uart). A scratch radio build (not
committed) power-cycled the module and sent the key on each of its two lines to the radio, with a wrong key as a
control, then timed the module's `+READY`:

| Run | `+READY` after supply on |
|---|---|
| no key | 472 ms |
| PTA14 (to the module), right key / wrong key | 473 / 476 ms |
| PTA13 (from the module), right key / wrong key | 472 / 472 ms |

The right key made no difference, so the ROM didn't stop for a loader: either BR23 has no UART loader or its pin
isn't one of these. (Sampling the line level instead was no use: a pull-up holds both lines high.)

## Lessons

- **3 s hang limit.** RadioFoundry records a crash and restarts when a task is blocked for 3000 ms ("Hang at ... in
  host"). A test that blocked the host link task for 12 s at every boot crash-looped the radio, and the debug link
  went with it. Keep work in the host link task well under 3 s.
- **Recovering a crash-looping radio without touching it.** `stub/stubtool.py PORT --board dm36 --wait 600 --probe`
  waits for the boot ROM, which comes round on one of the restarts; then `--attach --write-app IMAGE` and
  `--attach --boot reset`. The Baofeng bootloader and the Bluetooth module aren't touched.

## Tools

- [tools/jieli/e1.py](../tools/jieli/e1.py): Bluetooth E1 and JieLi's RCSP auth answer; `--test` for the check.
- [tools/jieli/rcsp.py](../tools/jieli/rcsp.py) `MAC`: authenticate, then the read-only queries. It drives a BLE
  bridge (`BLEI`, default a Windows `blei.exe`) over a line protocol: it prints `R ready`, then `N <char> <hex>` per
  notification; it takes `W <char> <hex>` (write) and `Q` (quit).
- The Windows helpers used (C#, built with the .NET Framework's csc against the WinRT metadata) lived outside the
  repository: `scan`, `gatt`, `read`, `adv` (adverts and scan responses), `ble` (scripted writes, every notify
  subscribed), `blei`, `classic` (inquiry, SDP), `pair`, `spp` (scripted SPP session).

## Open

- The chip: its marking (and the D+/D- pads) under the module's shield.
- A full flash dump through the USB download mode.
- Our module firmware with a BLE KISS API service, tested on a development board first.
- SPP from a phone (issue #36).

## Sources

- JieLi: [fw-AC63_BT_SDK](https://github.com/Jieli-Tech/fw-AC63_BT_SDK) (RCSP target info, the update handlers,
  UART update), [Android-JL_OTA](https://github.com/Jieli-Tech/Android-JL_OTA) (the `jl_bt_ota` library: opcodes,
  auth, UUIDs), [iOS-JL_Bluetooth](https://github.com/Jieli-Tech/iOS-JL_Bluetooth) (RCSP BLE UUIDs), all Apache-2.0.
- kagaimiq: [jielie](https://github.com/kagaimiq/jielie) (chip families, USB and UART keys),
  [jl-uboot-tool](https://github.com/kagaimiq/jl-uboot-tool).
- [hessu/aprs-specs BLE-KISS-API.md](https://github.com/hessu/aprs-specs/blob/master/BLE-KISS-API.md).
- RadioFoundry issue #452 (the DM-36 from its FCC filing).
