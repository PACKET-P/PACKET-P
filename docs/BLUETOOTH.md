# KISS and the terminal over Bluetooth (DM-36)

The research behind it (the JieLi chip, its RCSP protocol, the BLE KISS API, replacing the module's firmware and
its recovery paths) and the tools for the module are in a repository of their own, `dm36-jieli-bt-tools`.

The Baofeng DM-36 has a Bluetooth module. PACKET/P uses it to give a phone or a computer what the USB serial port
gives: the KISS TNC, or the TNC2-like terminal (connected packet, the monitor, the Frames and APRS Chat clients).
Bluetooth LE is the dependable way in; classic Bluetooth (SPP) works too, but not for long from Windows (below).

Status (2026-12-18), all on a DM-36 against a DM-32 at 438.800, low power, from Windows:

- KISS over BLE: 5 of 5 frames each way at 1200A (30 and 230 bytes) and 9600CI (230 bytes); no refused sends.
- KISS over SPP: 5 of 5 each way at 1200A (229 bytes), the SPP peer only listening in the second half.
- The terminal over BLE: a phone-style app (whole lines, no echo) and a terminal-style one (a byte per write, echo),
  and a connected session on the air: Connect to the DM-32, a line in converse (the DM-32 counted the I frame),
  Ctrl-C, Disconnect.
- The terminal over SPP: the commands answer, and a connected session on the air came up and carried a line; then
  the SPP link failed (below).
- Settings > Connections > Bluetooth: Off, KISS and Terminal each as described.
- Not tried: a phone (Android or iOS) app, the chat clients over Bluetooth, two peers at once.

## Using it

- **The setting.** Settings > Connections > Bluetooth: **KISS** (the default), **Terminal**, or **Off** (the module
  powered down). It applies to BLE and SPP alike.
- **Find the radio.** BLE: it advertises as `ET25SE_BLE_xxxxx`. Classic: `ET25SE_xxxxxx` at its own address (not the
  BLE one); it pairs with a numeric comparison (Windows confirms by itself) and offers SPP.
- **BLE serial service.** Service `0000ffe1-0000-1000-8000-00805f9b34fb`. Write to characteristic `ffe3` (write or
  write without response), subscribe to notifications on `ffe2`. No pairing.
- **SPP.** The Serial Port Profile (UUID 0x1101) after pairing: a COM port on Windows, any SPP app on Android.
- **KISS.** Port 0 data frames both ways, as on the USB serial port: AX.25 without its FCS. Frames to the air need the
  radio's own callsign as the source. SetHardware frames work as on the serial port (the packet mode, for one). On
  KISS a connected peer gets the TNC's frames from the start, so an app that only listens hears; the USB serial port
  gets none meanwhile. KISS over TCP and APRS-IS (USB network) take the frames before Bluetooth does.
- **Terminal.** The first byte a peer sends decides: a FEND (0xC0) is a KISS app, which then works as on KISS;
  anything else opens the terminal at its prompt, with the serial terminal's commands (HELP lists them). Until that
  first byte the TNC's frames stay with the USB serial port. Its echo: off when the first write is a whole line (a
  phone app that shows what it sends), on when it is a byte (a terminal program); `ECHO ON|OFF` changes it. `KISS ON`
  turns the session to KISS; a Ctrl-C at the start of a write turns it back. QUIT closes the terminal; the next byte
  opens it again.
- **Two terminals.** The Bluetooth terminal and the USB serial one each have their own text. The AX.25 link, the
  monitor (MONITOR ON) and a chat client belong to the terminal that started them; the other is told `?Link in use
  by Bluetooth` (or `USB serial`). An incoming connection goes to the USB serial terminal if it is open, else to the
  Bluetooth one. When the Bluetooth peer goes, its link is disconnected, its monitor turned off and its chat client
  told to quit.
- **Debug link.** View `pkt_diag`, keys `bt.*`: `bt.state` (off, boot, probe, on, absent), `bt.ver`, `bt.connected`,
  `bt.peers`, `bt.sess` (none, kiss, term), `bt.via` (ble, spp), counts (lines, bytes and frames each way, SPP
  payloads, terminal sessions and text, refused sends, sends again, time-outs), and `bt.log0`-`bt.log3`, the module's
  last four lines.

## SPP from Windows isn't dependable

Measured with a Windows 11 laptop:

- A fresh pairing's connection ends about 23 s in: Windows drops it ("aborted by the software in your host machine"),
  presumably setting up the module as the phone its class of device says it is (0x40020C, telephony).
- With the pairing kept, the module answers a send with `+ERR:4` from some 10-20 s into the connection, and keeps
  doing so while the peer's writes still arrive. The radio sending every 3 s didn't stop it. Perhaps the module can't
  send once the link goes to a low-power mode; not known.
- `+ERR:4` also came once just after a connection began, then never again in that session: the driver sends a
  refused send again (3 times, 300 ms apart), which covers that one.

KISS over SPP with traffic every few seconds passed. A phone may do better than Windows; not tried. BLE showed none
of this.

## The hardware

Found in the stock firmware (DM36.NRFB.01.020) and measured on a DM-36:

| | |
|---|---|
| Module | Baofeng "ET25" (`+VER:ET25_BFDZ_V1004`), dual mode: BLE (name `ET25SE_BLE_xxxxx`) and classic (`ET25SE_xxxxxx`, class 0x40020C) |
| UART | UART3 (0x14090000) on PTA13 (RXD) and PTA14 (TXD): IO_DIPLEX0 bits 13-16 cleared. 115200 8N1 |
| Supply | PTB16 (pin 0x30, `PIN_BT_ENABLE`), high = on. RadioFoundry holds it low at boot. Low stops the stock firmware but doesn't remove all power |
| Interrupt | UART3, PIC source 13 |

Classic offers three RFCOMM services once paired: 0x1101 (SPP), 0x111F (hands-free audio gateway) and
`fe010000-1234-5678-abcd-00805f9b34fb` (Baofeng's own, unknown). Its other BLE services, `d92cdaa6-...` and `ae00`
(`ae01` write, `ae02` notify), passed nothing to the UART when written.

## The module's protocol

Lines start with `+`, `OK` or `E` and end with CR LF. Measured:

| Direction | What | Meaning |
|---|---|---|
| module | `+READY` | started (about 0.3 s after supply on; a NUL comes before it) |
| radio, module | `AT+VER?`, `+VER:ET25_BFDZ_V1004` | version |
| radio, module | `AT+LENAME?`, `+LENAME:ET25SE` / `AT+DNAME?`, `+DNAME:ET25SE_xxxxxx` / `AT+PIN?`, `+PIN:0000` | BLE name, classic name, PIN |
| radio, module | `AT+AUTOCONN?`, `+AUTOCONN:0` / `AT+AGHF?`, `+AGHF:0` | auto-connect, hands-free gateway: both off |
| radio, module | `AT+SCAN=1`, `OK`, `+SCAN:<address>,<class>,<rssi>,<name>` ..., `+SCAN:000000000000` | a classic inquiry, about 13 s. Before one the module takes no classic connections; after it SPP pairs, so the driver sends it once at each power-up |
| module | `+CONN:<address>,HOSTDEVICE`, `+DISC:<address>,HOSTDEVICE` | a BLE central connected, gone |
| module | `+CONN:000000000000,SPP`, `+DISC:000000000000,SPP` | an SPP peer connected, gone |
| module | `+DATA:00,<len>` CR LF and len bytes | a BLE central wrote to `ffe3` (binary, as written) |
| radio, module | `AT+DATA=00,<len>` CR LF and len bytes, then `OK` | to the central as notifications on `ffe2` |
| module | `+ADATA:00,<len>` CR LF and len bytes | the SPP peer wrote |
| radio, module | `AT+ADATA=01,<len>` CR LF and len bytes, then `OK` | to the SPP peer |
| module | `ERR:1` / `+ERR:1` | a send with nothing connected on that transport |
| module | `+ERR:4` | an SPP send refused (above) |
| module | `+ERR:3` | `AT+DATA=<len>` (no channel) |

`<len>` is 1-3 decimal digits; zero padding is fine. A KISS frame goes in one send (the largest is about 800 bytes
escaped, under the 999 the length allows); terminal text goes in sends of up to 240 bytes. The next send waits for the
`OK` (or 1 s). Replies go on the transport the peer last wrote on; before it writes, on the transport of the last
`+CONN` (and on the other after an `ERR:1`). The module also has the AT commands of the hand microphone and headset
family RadioFoundry drives on the AnyTone AT-D578UV (`AT+AGHF`, `AT+MICGAIN`, `AT+SPKGAIN`, `AT+CONN=`, `+PTTKEY`,
`+PTTBATT`, `+HFREQ`); PACKET/P doesn't use them. The stock firmware's only `AT+ADATA=01` sends one CR.

## The module's commands

`AT+HELP?` lists them (2026-12-18; each line `+NAME.` with descriptions between, which the driver's line filter
mostly drops): VER, URATE, SCAN, DISC, CONN, LESCAN, LEDISC, LENAME, DNAME, AGHF, AUDIO, SPKGAIN, MICGAIN, SPKEN,
MICEN, PIN, AUTOCONN, Z, HELP, ADATA, DATA, TALK, HFDISCOVER, LANG, TONE, NSAGGRESS, NSSUPPRESS, PTTBATT, PTTNAME,
UPGRADE, LASTNO, HFHANGUP, HFANSWER, HFMICGAIN, HFBVRA, HFVGSM, HFPLAY, HFSTOP, HFPAUSE, HFNEXT, HFPREV, HFFAST,
HFREWIND, HFVOLUP. An unknown command answers `+ERR:7`. None sets a UUID, a service or a characteristic:
`AT+UUID?`, `AT+SUUID?`, `AT+LEUUID?`, `AT+SERVICE?`, `AT+GATT?` and the like all gave `+ERR:7`. Not tried, as they
may change the module for good: `URATE` (its baud rate), `Z` (perhaps a reset to defaults), `UPGRADE` (its firmware;
used since, see `docs/BLUETOOTH-FIRMWARE.md` in `dm36-jieli-bt-tools`).

### The BLE KISS API (aprs.fi, Mobilinkd)

The open BLE KISS API ([hessu/aprs-specs BLE-KISS-API.md](https://github.com/hessu/aprs-specs/blob/master/BLE-KISS-API.md))
has the TNC advertise service `00000001-ba2a-46c9-ae49-01b0961f68bb` (write `...0002`, notify `...0003`); aprs.fi on
iOS finds TNCs by it. The ET25's services are fixed in its own firmware (`ffe1`, `d92cdaa6-...`, `ae00`) and no
command changes them, so a stock DM-36 can't offer it: such apps won't list the radio. With our patch to the module's
firmware it does, and aprs.fi works (`dm36-jieli-bt-tools`, `docs/BLUETOOTH-FIRMWARE.md`); its version then ends in `V4K01`.
KISS over the stock `ffe1` service is the same KISS, so an app that takes a custom BLE serial service works.

## The code

- `src/pkt/pkt_bt.c`: the module (start-up, probe, the scan), the peers, the sessions (KISS, terminal), the sends.
  Portable; `tests/test_bt.c` runs it on a fake module.
- `src/pkt/pkt_bt_radio.c`: the radio's instance, wired to the APRS host side's shared KISS decoder (`APRS_KISS_BT`),
  its output (`aprs_host_frame_take`), the Bluetooth terminal (`aprs_host_bt_*`) and the setting.
- `src/pkt/pkt_term.c`: the terminal; `ECHO ON|OFF` came with this work.
- Patch 0156: `CONFIG_PKT_BT` (the DM-36 build only, `tools/build-image.sh`), `aprs_kiss_bt` (a KISS peer makes KISS
  live and isn't held off by the serial terminal), the host link task's poll and output hand-off, the Settings row,
  the debug view, `boards/dm36/bt_dm36.c` (UART3 through `platform/hrc7000/link_uart.c`, the supply), and UART3 in the
  debug link's register windows (for probing).
- Patch 0157: the Bluetooth terminal in `core/aprs/aprs_host.c` (its own text, which terminal owns the link, the
  monitor and the chat client), the setting's third value (`bt_term`, page 2 offset 483, was `reserved13`) and the
  row as a list.
- Patch 0158: the tunnel, the radio's serial port straight to the module's UART for the tools in
  `dm36-jieli-bt-tools`, a repository of its own; PACKET/P's own Bluetooth pauses meanwhile.
  The debug link's `BT` command (0x2A, operation 2) opens it, and its escapes are RadioFoundry's own tunnel's
  ([PR #2195](https://github.com/RadioFoundry/RadioFoundry/pull/2195)), so one tool serves both.

## Not done

- PACKET/P shows the module's version (`bt.ver`) but does nothing different for a patched one.
- A phone app: BLE serial apps (service `ffe1`) and SPP apps should both find it. Apps that look only for the BLE
  KISS API's service (aprs.fi on iOS) need the patched module (above).
- SPP from Windows past its first seconds (above).
- A connection indicator on the screen.
- The module's names: `AT+LENAME=` / `AT+DNAME=` would rename it (perhaps for good, in the module's own flash); not
  tried.
- The Bluetooth and USB serial rows together in Settings > Connections (docs/TODO.md 24).
