# KISS over Bluetooth (DM-36)

The Baofeng DM-36 has a Bluetooth module. PACKET/P uses it to carry the KISS TNC to a phone or a computer, the same
KISS TNC the USB serial port and KISS over TCP give. Connect from an app that speaks KISS over a Bluetooth LE serial
service. A connected app is the KISS host: it gets every frame the radio hears and its frames go on the air. Nothing
needs setting on the radio first.

Status (2026-12-18): working over Bluetooth LE between a DM-36 and Windows, on air against a DM-32 at 438.800 low
power, both ways: 5 of 5 frames each way at 1200A (30 and 230 bytes) and at 9600CI (230 bytes), no refused sends or
time-outs. The Settings row switches the module off (it stops advertising) and on again. Classic Bluetooth (SPP) and
phone apps aren't tried yet.

## Using it

- **Turn it on or off.** Settings > Connections > Bluetooth (on by default). Off powers the module down.
- **Find the radio.** It advertises as `ET25SE_BLE_xxxxx` (the module's own name; the last digits are from its
  address).
- **The serial service.** Service `0000ffe1-0000-1000-8000-00805f9b34fb`. Write KISS to characteristic `ffe3`
  (write or write without response), subscribe to notifications on `ffe2` for what the radio sends. No pairing.
- **KISS.** Port 0 data frames both ways, as on the USB serial port: AX.25 without its FCS. Frames to the air need
  the radio's own callsign as the source, as from any KISS host. SetHardware frames work as on the serial port
  (the packet mode, for one).
- **While an app is connected** the radio's TNC output goes to it, not to the USB serial port. The serial port's
  terminal keeps working for commands. KISS over TCP and APRS-IS (USB network) take the output before Bluetooth
  does.
- **Debug link.** View `pkt_diag`, keys `bt.*`: `bt.state` (off, boot, probe, on, absent), `bt.ver` (the module's
  version), `bt.connected`, and counts of lines, bytes, frames each way, refused sends and time-outs.

## The hardware

Found in the stock firmware (DM36.NRFB.01.020) and measured on a DM-36:

| | |
|---|---|
| Module | Baofeng "ET25" (`+VER:ET25_BFDZ_V1004`); BLE name `ET25SE_BLE_xxxxx` |
| UART | UART3 (0x14090000) on PTA13 (RXD) and PTA14 (TXD): IO_DIPLEX0 bits 13-16 cleared. 115200 8N1 |
| Supply | PTB16 (pin 0x30, `PIN_BT_ENABLE`), high = on. RadioFoundry holds it low at boot |
| Interrupt | UART3, PIC source 13 |

## The module's protocol

Lines start with `+`, `OK` or `E` and end with CR LF. Measured:

| Direction | What | Meaning |
|---|---|---|
| module | `+READY` | started (about 0.3 s after supply on; a NUL comes before it) |
| radio, module | `AT+VER?`, `+VER:ET25_BFDZ_V1004` | version |
| radio, module | `AT+LENAME?`, `+LENAME:ET25SE` / `AT+PIN?`, `+PIN:0000` | BLE name, PIN |
| module | `+CONN:<address>`, `+DISC:<address>` | a central connected, gone |
| module | `+DATA:00,<len>` CR LF and len bytes | a central wrote to `ffe3` (binary, as written) |
| radio, module | `AT+DATA=00,<len>` CR LF and len bytes, then `OK` | to the central as notifications on `ffe2` |
| module | `+ERR:1` (`AT+ADATA=01,...`), `+ERR:3` (`AT+DATA=<len>`) | refused commands |

`<len>` is 1-3 decimal digits; zero padding is fine. A KISS frame goes in one send (the largest is about 800 bytes
escaped, under the 999 the length allows). The next send waits for the `OK` (or 1 s). The module also has the AT
commands of the hand microphone and headset family RadioFoundry drives on the AnyTone AT-D578UV (`AT+AGHF`,
`AT+MICGAIN`, `AT+SPKGAIN`, `AT+AUTOCONN`, `AT+SCAN`, `AT+LESCAN`, `+PTTKEY`); PACKET/P doesn't use them.

Its other GATT services, `d92cdaa6-…` and `ae00` (`ae01` write, `ae02` notify), passed nothing to the UART when
written.

## The code

- `src/pkt/pkt_bt.c`: the module (start-up, probe), the link, the tunnel, the frames. Portable; `tests/test_bt.c`
  runs it on a fake module.
- `src/pkt/pkt_bt_radio.c`: the radio's instance, wired to the APRS host side's shared KISS decoder
  (`APRS_KISS_BT`) and output (`aprs_host_frame_take`), and to the setting.
- Patch 0156: `CONFIG_PKT_BT` (the DM-36 build only, `tools/build-image.sh`), `aprs_kiss_bt` (a connected central
  makes KISS live and isn't held off by the serial terminal), the host link task's poll and output hand-off, the
  Settings row, the debug view, `boards/dm36/bt_dm36.c` (UART3 through `platform/hrc7000/link_uart.c`, the supply),
  and UART3 in the debug link's register windows (for probing).

## Not done

- Classic Bluetooth SPP: the module may offer it (`AT+SCAN`); untested.
- A connection indicator on the screen.
- The module's name: `AT+LENAME=` would rename it (perhaps for good, in the module's own flash); not tried.
