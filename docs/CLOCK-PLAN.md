<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The PACKET/P Authors -->
# A wall clock for the DM-32UV: plan

Status (2026-12-10): phases 1-3 written as patch 0102 (`clock-rtc-gps`, branch `clock`), host-tested, not yet run on
a radio. It replaces `../RTC-PLAN.md` (2026-12-09, RadioFoundry level) for PACKET/P. Every claim below was checked
against `build/rf` (patches 0001-0095 plus `src/pkt`), the HR_C7000 documents in `../datasheets/`, and a VM build of
the `whatspac` HEAD.

## What patch 0102 has (and leaves out)

PACKET/P only (user): one switch, `CONFIG_CLOCK` (off in RadioFoundry, on in `tools/build-image.sh`), the driver built
for the DM-32 alone.

| Part | Where | Notes |
|---|---|---|
| RTC driver | `platform/hrc7000/rtc_hrc.c` (I2C2, polled, 2 ms bounded waits), `rtc_hrc_seq.c` (register sequences) | `hal/hal_rtc.h`, `board.rtc` on the DM-32. Epoch 1970, floor the image's day |
| Clock service | `core/time/clock.c`, `civil.c` | Sources and precedence as in §2; GPS rules as in §3; RTC written just after a second turns (no sleep), aligned to the RTC's second at start; follows the RTC every 10 min while GPS isn't leading |
| GPS | `position_nmea` hands RMC to `clock_rmc` | Only while Settings > Location > GPS is on: the GPS is never woken for the time (user) |
| CPS | `C` 6 7 sets the clock | |
| Debug link | `DL_CMD_CLOCK` 0x29: get, set, clear, raw | `tools/rfoundry_debug.py clock [get|set [now|UNIX]|clear|raw REG [VAL]|dump]` |
| Settings | `settings_t.clock_tz_min`, `clock_dst`, `clock_flags` (page 2, 540-543) | Zone in 15-minute steps; daylight saving Off / EU / US; Sync from GPS |
| UI | Settings > Clock (after My radio: no digit key or Up path moves; key 0 on the DM-32): Time (the page), Time zone, Daylight saving, Sync from GPS | The page (`ui_clock.c`): Time, Date, Set by. 24 hours only. No status-bar clock (user). Screens: `docs/screens/clock_*.png` |
| Tests | `clockTest` (in `tools/ci.sh`), `uiFlowTest` CK flows, `settingsTest` offsets | |

Not in it: the drift estimate (phase 5, only if H7 shows it's needed), times of day in the lists and `DAYTIME`
(phase 4: none wanted yet), the network source's caller (WhatsPac).

**Checking it on the radio** (the hardware checks below, with this image):

```
python3 tools/rfoundry_debug.py --port /dev/ttyUSB0 clock dump     # the RTC's registers
python3 tools/rfoundry_debug.py --port /dev/ttyUSB0 clock          # clock.valid, rtc.ok, rtc.errors
python3 tools/rfoundry_debug.py --port /dev/ttyUSB0 clock set now  # H2: set it; `clock` again a minute later
```

Then power off with the knob for 10 minutes (H3), and with the battery out (H4): `clock` should report
`clock.src=1` (the RTC) and the right time. `rtc.errors` above 0 means the bus timed out: try `RTC_REQ_HOLD` (§1).

The radio keeps UTC through power-off in the HR_C7000's own RTC. It sets that clock from GPS, the CPS, the debug link,
the user or (later) a WhatsPac server. It is not shown in the status bar or on Home (user decision, 2026-12-10). It
serves timestamps, and Settings > Clock shows it. Times are local, 24 h, with a zone and daylight saving. Until
something has set the clock, nothing shows a time, as `docs/spec/radio-features.md` 5.6 requires.

## Why now

- **WhatsPac** (`docs/WHATSPAC-PLAN.md`) stamps messages in Unix seconds and posts in Unix milliseconds. With no time,
  it refuses to send. It also proposes learning time from the server (`ue` for our own call, `ls` field): that becomes
  the `network` source here.
- **Times of day** instead of "3h ago" in the APRS lists. That part is optional (see Consumers). There is no
  status-bar clock (user decision).
- **The tests**: the HIL tests need to set and read the clock without the UI.

## Measured headroom (VM build, 2026-12-10)

`tools/prepare.sh && tools/build-image.sh` for `whatspac` at e6b9a988 (patches 0001-0095), run in the packetp-dev
container on the VM. It did not write the shared `packetp-out` volume.

| Region | Used | Size | Free |
|---|---|---|---|
| FLASH (app, below the codec slot) | 539,404 B | 901,120 B (880 KB) | **361,716 B** |
| RAM (0x10000..0x56000, `memory_nocodec.ld`) | 183,912 B | 286,720 B | **102,808 B** |
| of which the RTOS heap (`.rtos_heap`, `ucHeap`) | 33,280 B (0x8200) | | its minimum free is a runtime figure (HIL `tasks.heap_min_free`) |
| MODEM_BSS (0x18004F90..0x18007EF0) | 6,144 B | 12,128 B | 5,984 B |

The clock costs about 4-5 KB of flash and under 200 B of RAM (see Cost and power). Room is not the issue.
WHATSPAC-PLAN's "about 26 KB free" is older than patch 0073 (no codec host), which gave back 75 KB.

## What exists today (checked)

| Piece | Where | What the code actually does |
|---|---|---|
| RTC hardware | HR_C7000 RTC behind the internal I2C2 (0x14080000), 7-bit address 0x70 | `boards/dm32/board.toml` says `rtc = "backed"`. The only source is `hardware-dm32.md` 1 ("32.768 kHz RTC crystal with coin cell backup"), which cites nothing. **Not measured.** |
| RTC register map | `docs/spec/hardware-dm32.md` 3.3; HR_C7000 document 2, 4.9 (`datasheets/HR_C7000_Document_2.txt` lines 6467-6800) | Registers 0x00-0x17 below. 3.3 says "RadioFoundry writes 0x07" to CCR, but **RadioFoundry has no RTC code at all**: a grep of `build/rf` for the I2C2 base, `rtc` or 0x70 finds none. The 0x07 is presumably what the stock firmware writes. |
| Stock firmware's epoch | DM-1801 Pro (same SoC, same RTC): `hardware-dm1801pro.md` 8.2 | Day count = **days since 1970-01-01**. With VSTAT clear or day 0, it soft-resets the RTC and loads 2016-09-02 16:45:20. Nothing is known about the DM-32 stock firmware. `research/stock/DM32.01.01.049.bin` has one unaligned hit for 0x14080000 and nothing else, so it isn't readable as plain code. |
| I2C driver | none | No DesignWare I2C master driver on `platform/hrc7000` (I2C0's ALPU is never spoken to; the FD6818 and the broadcast tuner are bit-banged). `IRQ_I2C2 = 9` is only named in `platform.h`. |
| Uptime | `hal/hal_time.h` | `hal_millis()` (u32, wraps after 49.7 days), `hal_micros()`, delays. No wall clock. |
| GPS power | `platform/hrc7000/gps_hrc.c`, `drivers/gps/gps_rx/gps_power` | The ATGM336H (`hardware-dm32.md` 12) is powered for a 5 s probe at boot, then **only while Settings > Location > GPS is on**. `settings_t.gps` defaults to 0, so GPS is off by default. Power is pin 0x2C, active low. |
| PPS | `boards/dm32/pins.h` | **None.** Only `PIN_GPS_RXD` (UART1 RX, 9600 8N1) and `PIN_GPS_POWER`. The module's TX input isn't wired either (unverified). |
| NMEA time | `core/position/nmea.c` `nmea_parse` | RMC and GGA keep `utc_hms` (whole seconds: `fixed(..., 0)` drops the fraction) whatever the status. RMC keeps `date` (ddmmyy) when it is non-zero, **with or without a fix** (status V parses; coordinates are checked only with A). |
| NMEA time, stored | `core/position/position.c` `position_nmea` | Stores date and time with their arrival `now_ms`, for the board GPS and for host NMEA alike. **But the only reader that returns the date, `position_utc_fields`, is built only with `CONFIG_SATELLITE_TLE`, which PACKET/P turns off** (`tools/build-image.sh`). `position_gps()` returns `utc_hms` without a date. The clock therefore takes its own copy in `position_nmea` (below). |
| Host NMEA | debug link `DL_CMD_APRS` op `DL_APRS_OP_NMEA` (`debuglink_position.c`), APRS host port | Feeds `position_nmea(..., gps=false)`. This is the HIL's way to fake a GPS stream. |
| CPS set-clock | `core/cps/cps_openfw.c` `cmd_control` | Built (`CONFIG_CPS_OPENFW` follows `CONFIG_HOSTLINK`, and `cps_openfw.o` is in the map). **`C` 6 7 is parsed and ignored**: it falls into `default: // LEDs, AMBE mode, sound buffers, clock, wait: nothing to do here`. `docs/spec/open-firmware-cps.md` defines it as Unix time UTC, LE u32, in bytes 3-6. |
| Debug link | `core/debuglink/debuglink_proto.h` | No clock command and no clock view keys. CHIP_REG and READ_MEM can't reach the RTC: their SoC windows (`platform/hrc7000/mem_window.h`) leave out 0x14080000, and the RTC sits behind I2C transactions anyway. **The command numbers 0x29 and up are free**, as are 0x12-0x14 and 0x16-0x18. |
| TNC2 terminal | `core/aprs/aprs_host.c` `t_get`/`t_set`, `core/pkt/pkt_term.c` `params[]` | MYCALL, MODE, PACLEN, ... There is no `DAYTIME`. |
| `CONFIG_RTC` | `docs/build-config.md`, `docs/spec/radio-features.md` 5.6 | Named in prose only. Not in `config/features.mk`, and **not in `tests/hil/features.toml`**. |
| Date maths | `core/satellite/tracking.c` (ddmmyy + hhmmss to Unix), `orbit.c` | Loops over the years, and builds only with `CONFIG_SATELLITE_TLE`. Not reusable here. |
| UI refresh | `core/ui/ui_app.c` | `REFRESH_MS` 1000: the screen is redrawn every second anyway, so a clock adds no wake-ups. |

### RTC-PLAN.md corrections

1. *"RMC date and time are kept even without a fix"*: true in `position.c`, but PACKET/P has no getter for the date
   (`position_utc_fields` is satellite-only). The clock needs its own hook.
2. *"Check what the DM-32 does with CPS option 7"*: it ignores it.
3. *Step 1, "read registers 0x00-0x04 and 0x12 over the debug link (or a temporary diag command)"*: the existing debug
   link can't, because no window covers I2C2 and the registers are reached by I2C, not by MMIO. The hardware check
   needs the Phase 1 image (driver + debug command).
4. *"`CONFIG_RTC` ... (`docs/build-config.md`, `tests/hil/features.toml`)"*: it isn't in features.toml. Adding it as
   a hardware switch means an entry there, and a `BOARD_NOT_WRITTEN`/`BOARD_UNSUPPORTED` line in every other board's
   `config.mk` (`tools/boards.py check`).
5. *Epoch "pick 1970 or 2000"*: the DM-1801 Pro's stock firmware already uses 1970 on this exact RTC, so 1970 it is.
   Its range (65,536 days) ends 2149-06-06. The datasheet's "65526 days" is a typo.
6. *GPS sync rules*: they miss the GPS-UTC leap-second offset. Before the almanac's UTC parameters arrive (up to 12.5
   min after a cold start), a receiver can report time 18 s off. They also miss the build-time floor. Both are added
   below.
7. `hardware-dm32.md` 3.3's "RadioFoundry writes 0x07" (not RTC-PLAN's own claim, but RTC-PLAN leans on 3.3) is wrong:
   nothing writes it. That spec line gets fixed in Phase 1.

## Design

### 1. The RTC driver: `platform/hrc7000/rtc_hrc.c` (new)

**The bus** (`hardware-dm32.md` 3.3; DesignWare I2C at 0x14080000, APB 84 MHz):

- **Set-up, once:** ENABLE (0x6C) = 0; CON (0x00) = 0x65; INTR_MASK (0x30) = 0x40; FS_SCL_HCNT (0x1C) = 0x61;
  FS_SCL_LCNT (0x20) = 0x68 (about 400 kHz); TX_TL = RX_TL = 6. The driver polls. No interrupt, so IRQ 9 stays off.
- **Write one register:** ENABLE = 0; read CLR_INTR (0x40); TAR (0x04) = 0x70; ENABLE = 1;
  DATA_CMD (0x10) = reg; DATA_CMD = value; START (0xA0, non-standard) = 1; wait for STATUS (0x70) & 0x05 == 0x04;
  START = 0; ENABLE = 0; wait for ENABLE_STATUS (0x9C) bit 0 to clear.
- **Read one register:** drain the RX FIFO (STATUS bit 3); the same opening; DATA_CMD = reg; DATA_CMD = 0x100;
  START = 1; wait for STATUS bit 3; read DATA_CMD.
- **Every wait is bounded** (2 ms against `hal_micros`). A time-out counts `rtc.errors` and returns false, so the
  clock falls back to "no RTC". A dead RTC never hangs the housekeeping task.
- **If every read returns 0** on the first bench run, try system control 0x11000058 `RTC_REQ_HOLD` (bit 0 "RTC output
  clamp hold", reset value 1; document 2, 4.4.4.2) as the first suspect. Inferred, not known.

**The RTC registers** (document 2, 4.9.4-4.9.5):

| Reg | Name | Use here |
|---|---|---|
| 0x00-0x02 | VAL_S / VAL_M / VAL_H (6, 6, 5 bits, RO) | the time of day |
| 0x03-0x04 | VAL_D_L / VAL_D_H (RO) | days since 1970-01-01 |
| 0x05-0x0B | MATCH_*, MATCH_VEN, MATCH_VSTAT | the alarm. Unused for the alarm (CCR bit 0 stays 0). MATCH_D_L/H and MATCH_H can hold the last load's day and hour for the drift estimate (Phase 5): battery-backed scratch that dies with the time it describes |
| 0x0C-0x10 | LOAD_S, LOAD_M, LOAD_H, LOAD_D_L, LOAD_D_H | the time to load |
| 0x11 | CCR: bit 2 load (self-clearing), bit 1 run, bit 0 interrupt enable | **0x06** to load and run, never 0x07 (no interrupt) |
| 0x12 | LOAD_VSTAT bit 0 | 0 before a load, 1 after: "the time is valid" |
| 0x13 | RSTAT (read clears) | unused |
| 0x14-0x16 | CLKDIV_NUMER_L/H, _VLD | left at reset (VLD 0 = divide by 32768). An integer divider trims in 30.5 ppm steps, too coarse for drift (§6) |
| 0x17 | SOFT_RST_N | 0, wait 25 ms, 1: the datasheet's first-power-up reset |

**Functions** (`platform/hrc7000/rtc_hrc.h`), split so the host test can run the logic without MMIO:

- `rtc_hrc_codec.c` (pure C, host-tested):
  - `rtc_regs_to_unix(const uint8_t r[5], uint32_t *unix)`: false if H > 23, M or S > 59, or the day is outside the
    plausible window (below).
  - `rtc_unix_to_regs(uint32_t unix, uint8_t r[5])`.
  - `rtc_read_consistent(ops)`: reads S, M, H, D_L, D_H, then S again, and repeats (at most 3 times) if the second S
    differs. Each register is its own I2C transaction, so one read can straddle a carry.
  - `rtc_load(ops, unix)`: VSTAT = 0; LOAD_S..LOAD_D_H; CCR = 0x06; poll until CCR bit 2 clears (bounded at 10 ms);
    VSTAT = 1. The order follows the datasheet (4.9.3.1 step 7), so a power cut mid-load leaves VSTAT 0, not a
    half-loaded time marked valid.
  - `rtc_start(ops)`: reads VSTAT. If it is 1 and the time is plausible, the RTC is valid and is left alone (CCR
    already runs). Otherwise: soft reset (0x17), CCR = 0x00, VSTAT stays 0, and the RTC reports "not set". We don't
    load a made-up date, as the 1801 stock firmware does.
- `rtc_hrc.c`: the I2C2 bus code, and the `hal_rtc_t` the board points at.
- **Plausibility window:** day ≥ `RFOUNDRY_GIT_TIME / 86400 - 1` (the image's commit day; 2025-01-01 when the stamp is
  0) and day ≤ that + 100 years. A cell that lost power but kept VSTAT, a counter reset to 0, and junk all fail this.
  (`RFOUNDRY_GIT_TIME` is defined for any source that names it: Makefile `VERSION_OBJ`.)

**HAL:** a new `hal/hal_rtc.h`:

```c
typedef struct {
	bool (*read)(uint32_t *unix_s);		// false: not set, implausible, or bus error
	bool (*write)(uint32_t unix_s);		// loads and marks valid; call it on a second edge (clock.c does)
	void (*invalidate)(void);		// VSTAT = 0 (debug link "clock clear", tests)
	bool (*raw)(uint8_t reg, int16_t wr, uint8_t *rd);	// debug link, regs 0x00-0x17 only; wr < 0 = read
	uint32_t (*errors)(void);
} hal_rtc_t;
```

`board_t` gains `const hal_rtc_t *rtc; // NULL: no clock chip, or not built` (`hal/board.h`, beside `gps`).
`boards/dm32/board.c` sets `.rtc = &hrc_rtc` under `CONFIG_RTC`. `board_init()` already runs before `settings_init()`
in `core/app/app.c` `startup_task`.

**Switch:** `CONFIG_RTC ?= y` in `config/features.mk`, plus `[feature.rtc] switch = "RTC" hardware = "a real-time
clock the firmware can set" spec = "docs/spec/radio-features.md"` in `tests/hil/features.toml`.

- **dm32 and dm1801pro** build it: same RTC, both say `backed`.
- **rt10** is the same SoC with an unbacked RTC: build it too. It still keeps time across a reset.
- **db25d**: `unknown`.
- **STM32 boards**: `BOARD_NOT_WRITTEN += RTC # no STM32 RTC driver yet`.

The clock *service* builds without `CONFIG_RTC`. It then has RAM time only.

### 2. The time service: `core/time/clock.{c,h}` and `core/time/civil.{c,h}` (new)

Add `core/time` to `CORE_DIRS` in the Makefile (always on: it is small, and WPS and the UI call it).

```c
typedef enum { CLOCK_SRC_NONE, CLOCK_SRC_RTC, CLOCK_SRC_GPS, CLOCK_SRC_CPS, CLOCK_SRC_HOST, CLOCK_SRC_USER,
	       CLOCK_SRC_NETWORK, CLOCK_SRC_COUNT } clock_src_t;
typedef struct {
	uint32_t unix_s;	// UTC
	uint16_t ms;		// 0-999, from the hal_millis anchor
	uint8_t src;		// clock_src_t: what set the time in use
	uint16_t err_s;		// the error bound now, s (grows with age, §6)
} clock_now_t;

void clock_set_lock(void (*lock)(void), void (*unlock)(void));	// as position_set_lock
void clock_init(void);			// startup_task after settings_init: settings, then the RTC read
void clock_poll(uint32_t now_ms);	// startup_task's 100 ms housekeeping loop: every RTC access happens here
bool clock_now(clock_now_t *out);	// false: no time (show none, stamp none)
uint32_t clock_unix(void);		// 0 = none
uint64_t clock_unix_ms(void);		// 0 = none (WPS posts)
uint32_t clock_unix_at(uint32_t ms);	// a hal_millis() stamp from this power cycle as Unix time, 0 = none
bool clock_set(uint32_t unix_s, uint32_t at_ms, uint8_t src);	// unix_s was true at hal_millis() == at_ms
void clock_nmea(const nmea_fix_t *x, bool gps, uint32_t now_ms);	// from position_nmea, after nmea_parse
// civil.h: clock_days_from_civil(y, m, d), clock_civil_from_days(days, &y, &m, &d), clock_split(unix, tz_min, &tm),
// clock_fmt_hm(buf, tm) -> "14:05" (24 h only)
```

**State.** A RAM anchor (`base_unix`, `base_ms`, `src`, `err_s`, and the time `set_ms` it was set) under the lock, the
same pattern as `position.c`. `radio_task.c` hands both services their lock functions (`position_set_lock` at line
401 does this today). Readers copy the anchor under the lock and work out the time outside it.

- `hal_millis` wraps at 2^32 ms: the anchor is re-based every hour from itself, so `now_ms - base_ms` never nears the
  wrap.
- The anchor drifts with the 24 MHz crystal (perhaps ±20 ppm, 1.7 s a day). `clock_poll` compares it with the RTC
  every 10 minutes and re-anchors when they differ by 1 s or more. It doesn't do this while GPS is fresh: then GPS
  leads.

**Only `clock_poll` touches the RTC.** It runs on the housekeeping task, which already does the flash saves.
`clock_set()` and `clock_nmea()` run on other tasks (UI, debug link, the CPS on the host link, the GPS task). They
update the RAM anchor at once and set `rtc_pending`. `clock_poll` writes it out. So there's no I2C from the GPS task,
no lock held across a transaction, and no second user of I2C2.

**Boot.** `clock_init` reads the RTC. If it is valid, the anchor comes from `src = rtc` at once, with ±1 s. The RTC
has no sub-second readout, so `clock_poll` then watches VAL_S at its 100 ms cadence for up to 1.2 s. When the second
changes it re-anchors to that tick, about 12 reads in all, for ±100 ms.

**Writing on a second edge.** To load the RTC, `clock_poll` sleeps (`hal_delay_ms`) until the anchor's next second
boundary, then calls `rtc_load(unix + 1)`. Whether a load also resets the RTC's internal divider phase is not
documented. Bench check B3 measures it. If it doesn't, the RTC's seconds lag the load by up to 1 s, and the boot
alignment above still sees the true phase.

**Sources and precedence.** Each set carries an error bound:

| Source | Set by | Error bound | Writes the RTC |
|---|---|---|---|
| gps | a validated board-GPS RMC (§3) | 1 s (no PPS; the 9600-baud sentence delay is compensated by a measured constant, `CLOCK_GPS_LATENCY_MS`) | per §3 |
| host | debug link `clock set`; host NMEA (debug link or APRS host port) under the §3 rules; TNC2 `DAYTIME` (optional) | 2 s (NMEA: 1 s) | yes |
| cps | `C` 6 7 | 2 s | yes |
| user | Settings > Clock > Set time (to the minute; seconds = 0 at OK) | 30 s | yes |
| network | WPS `ue` self `ls` (WHATSPAC-PLAN) | 10 s (packet latency, digipeaters) | only if the RTC isn't set |
| rtc | the RTC at boot | 1 s + the drift bound (§6) | no |

- A set from gps, host, cps or user always replaces the time in use. These are deliberate, or GPS.
- network replaces it only when there is no time, or when the current `err_s` is above 30 s (an old RTC set with
  large drift).
- After any accepted set, the RTC is written within one housekeeping tick plus the edge wait.

**Wiring:**

- `core/position/position.c` `position_nmea`: right after a successful `nmea_parse`, outside the lock, call
  `clock_nmea(&x, gps, now_ms)`. The GPS-off rule above it already drops board sentences while Settings > Location >
  GPS is off. `clock_nmea` copies the few fields it needs under the clock lock and returns. The validation runs in
  `clock_poll`.
- `core/cps/cps_openfw.c` `cmd_control` case 6: add `case 7: clock_set(get32le(req + 3), hal_millis(),
  CLOCK_SRC_CPS);`. The spec says no programming session is needed for it.
- `core/app/app.c` `startup_task`: call `clock_init()` after `settings_init()` and before `ui_start()`, so the first
  screen's timestamps have the time. Call `clock_poll(hal_millis())` in the loop beside `settings_poll`.

### 3. GPS time: when it is trusted

Facts: there is no PPS. Sentences arrive once a second at 9600 baud, whole seconds after parsing. GPS powers only
while Settings > Location > GPS is on (default off). The DM-32 has not yet shown a GPS fix (`docs/feature-matrix.md`:
"GPS data seen, no fix yet"). So GPS time is a later bonus, not the first source.

`clock_poll` takes a board-GPS (or host-NMEA) RMC as a **candidate** only when all of these hold:

1. Status A. GGA quality alone isn't enough, because GGA has no date.
2. `utc_valid` and `date_valid`.
3. The year, read as 20yy, is between 2025 and 2099, and the time is at or after the build floor (§1). This rejects
   the receiver's no-fix defaults and a GPS-week rollover (which goes back about 19.6 years, below the floor).
4. It agrees with the previous candidate: their `unix - arrival_ms / 1000` are within 1 s of each other. One
   corrupted sentence can't set the clock.

The time is `unix(date, utc_hms)` at `arrival_ms - CLOCK_GPS_LATENCY_MS`. `arrival_ms` is the `now_ms`
`position_nmea` already gets, when the line completed.

Then:

- **RAM time follows** every candidate pair at once: `src = gps`, `err_s = 1`. Timestamps use GPS time while GPS is
  fresh.
- **RTC write rules:**
  - The RTC isn't set (or is in error): write at the first candidate pair.
  - Otherwise write only if |GPS - RTC| ≥ 2 s, that offset has held within ±1 s over 3 checks a minute apart, and
    either the fix has been continuous for 15 min (the leap-second window) or |offset| ≥ 60 s (clearly not a leap
    second).
  - Small corrections (under 60 s) happen at most once every 6 h. Big ones (a wrong hand set) happen as soon as the
    3 checks agree.
  - Each write is about 8 I2C register writes. The RTC has no wear; the throttle keeps the drift estimate clean and
    stops the clock jittering by a second when the sentence delay varies.
- **The setting** Settings > Clock > Sync from GPS (default on) turns all of this off. Host NMEA follows the same
  rules, as `src = host`.

**Power:** the clock never powers the GPS (user decision, 2026-12-10). It takes GPS time only while the GPS is on
for position. Otherwise the RTC carries the time.

### 4. Time zone, daylight saving and format

- **Zone:** `int16_t` minutes, -720..+840 in 15-minute steps (covers +05:45, +12:45 and +14:00). Shown as `UTC+01:00`.
  This is standard time; daylight saving is added on top.
- **Daylight saving:** a setting, Off / EU / US, in Phase 3 (user decision). It costs about 200 B of code.
  - **EU:** +1 h from the last Sunday of March to the last Sunday of October, changing at 01:00 UTC.
  - **US:** +1 h from the second Sunday of March to the first Sunday of November, changing at 02:00 local.
  - The default is Off. A UK user sets UTC+00:00 and EU.
  - `clock_local()` applies zone + DST. The RTC always holds UTC, so a change of rule or zone never touches it.
- **Format:** 24 h only, `14:05` (and `14:05:23` on the Set time page). No 12 h option (user decision).
- **Storage** in `core/settings/settings.h`, appended to page 2 after `aprs_msg_recent`. An older record reads 0,
  each field's default:

  ```c
  	// The clock (docs/CLOCK-PLAN.md; appended: an older record reads 0)
  	uint8_t clock_dst;		// 0 off, 1 EU, 2 US
  	uint8_t clock_flags;		// SETTINGS_CLOCK_NO_GPS 0x01 (0 = sync on)
  	int16_t clock_tz_min;		// -720..840, multiples of 15
  ```

  - That is 4 bytes: `settings_t` goes from 540 to 544, still 4-aligned. Update the size check in
    `core/settings/settings.c` line 33 and `docs/spec/settings-store.md` 3.
  - WHATSPAC-PLAN also appends to page 2 (its baseline, about 120 B). Whichever branch lands second rebases its block
    after the other.
  - Phase 5 adds `int16_t clock_ppm10; uint16_t reserved14;` (4 bytes).
  - The time itself is never stored in settings. It lives in the RTC.

### 5. The UI

**No status-bar or Home clock** (user decision, 2026-12-10). The planning measurement is kept for the record. At
220x310 a quiet Home has 65 px free and `14:05` needs 54 px, but any unread message or APRS pill leaves no room. The
time shows only on the Set time page and in the timestamps of the consumers (§8).

**Settings > Clock.** A new group, `GROUP(TRN(SET_ROW_CLOCK, "Clock"), s_clock)` in `core/ui/ui_menus.c` `groups[]`.
It goes **last, after Advanced**, so no existing group's digit shortcut moves: `uiFlowTest` and the HIL key scripts
use them.

| Row | Kind | Setting |
|---|---|---|
| Time zone | its own page, like the reference trim page (`trim_screen`): Up/Down ±15 min, shows `UTC+01:00` | `UI_SET_CLOCK_TZ` |
| Daylight saving | LIST Off / EU / US | `UI_SET_CLOCK_DST` |
| Set time | ACTION `SA_CLOCK_SET`: an entry page. Top: today's local time, date, source and age ("14:05:23 · GPS · 3 min ago", or "No time"). Below: digits `YYYY-MM-DD hh:mm` in local time; OK sets UTC = local - zone, src user, and shows a "Clock set" toast | n/a |
| Sync from GPS | TOGGLE (dimmed without a GPS, as Location's rows are) | `UI_SET_CLOCK_GPS` |

- The `UI_SET_*` ids go through `ui_svc_storage.c` get/set into `settings_t`, the pattern `UI_SET_GPS` uses
  (lines 298 and 546).
- The UI shows the time in use; it doesn't own it. Settings changes call `clock_tz_changed()` so open screens redraw their times.
- `ui_gps.c` (the GPS screen) can add "UTC 13:05:23" when the GPS has time. That is a one-line, optional
  `clock_now` read.

**Strings.** New keys, named by `docs/dev/translating.md`'s rules, for example:

- `SET_ROW_CLOCK` "Clock"
- `SET_LABEL_DST` "Daylight saving", `VALUE_DST_EU` "EU", `VALUE_DST_US` "US"
- `SET_LABEL_TIME_ZONE` "Time zone"
- `SET_LABEL_SET_TIME` "Set time", `CLOCK_TITLE_SET_TIME` "Set Time"
- `SET_LABEL_GPS_SYNC` "Sync from GPS"
- `CLOCK_SRC_*` ("GPS", "Clock chip", "Computer", "CPS", "Set by hand", "Network")
- `CLOCK_NO_TIME` "No time", `CLOCK_TOAST_SET` "Clock set"

Translate them into `core/ui/lang/es.po`, `fr.po`, `it.po` and `zh.po`. Spanish is still translated although
`CONFIG_LANG_ES=n` builds it out. `tools/i18n.py` checks the catalogs, and CI fails on a missing string.

### 6. Drift

- A 32.768 kHz watch crystal is typically ±20 ppm at 25 °C, worse cold: up to 1.7 s a day, about a minute a month.
- `err_s` for `src = rtc` grows as 1 s + 20 ppm × the time since the RTC was last set. The load's day and hour are in
  MATCH_D/MATCH_H (§1), so a reboot knows the age.
- **Phase 5, only if bench check B7 shows more than about 5 ppm:**
  - When a GPS candidate arrives at least 24 h after the last RTC load, with no load since, take
    ppm = offset / elapsed. Keep a running mean in `settings_t.clock_ppm10` (ppm × 10). The crystal's own error
    survives a dead coin cell, so it belongs in settings.
  - Apply it on read: `rtc_corrected = rtc + (rtc - last_load) * ppm`.
  - Hardware trim through `RTC_CLKDIV_NUMER` is not used: its step is 1/32768 (30.5 ppm).

### 7. The debug link and the host

**A new command, `DL_CMD_CLOCK = 0x29`** in `core/debuglink/debuglink_proto.h`, with a handler in
`core/debuglink/debuglink_clock.c`, a row in `docs/spec/debuglink.md` 3 (new 3.31), and a method in
`tools/rfoundry_debug.py`:

| Op | Request | Reply after the status |
|---|---|---|
| 0 GET | none | unix u32, ms u16, src u8, err_s u16, rtc state u8 (0 none, 1 valid, 2 not set, 3 error), rtc unix u32 (0 = not read) |
| 1 SET | unix u32 [+ src u8, default host] | none. Accepted as `clock_set(unix, hal_millis(), src)` |
| 2 CLEAR | none | none. RTC VSTAT = 0 and the RAM time dropped (to test the "no time" paths) |
| 3 RAW | reg u8 [+ value u8] | the register read back u8. Regs 0x00-0x17 only, else bad argument. Writes are logged |

**A view section `clock`** (the next `DL_VIEW_*` number). Keys:

- `clock.built clock.valid clock.unix clock.src clock.err_s`
- `clock.tz_min clock.fmt clock.gps_sync`
- `clock.rtc` (none/valid/not_set/error), `clock.rtc_unix clock.rtc_vstat clock.rtc_errors clock.rtc_writes`
- `clock.edge_ms` (the boot second-edge alignment's result)
- `clock.gps_cand clock.gps_offset_s clock.gps_fix_s clock.last_gps_write_s`
- `clock.ppm10` (Phase 5)

**`rfoundry_debug.py clock`** takes `show` (prints the radio's time, the host's time and the difference), `set now`,
`set 2026-12-10T14:05:00Z`, `set UNIX`, `clear` or `raw REG [VALUE]`.

**Other host paths:**

- **CPS:** `C` 6 7 starts working (§2). `tests/hil/test_cps.py` gets a case for it.
- **TNC2 terminal (optional):** add `DAYTIME` to `pkt_term.c` `params[]` and `aprs_host.c` `t_get`/`t_set`. It takes
  the TNC2 form `yymmddhhmm[ss]`, in UTC, as `src = host`. That's cheap, and it is what a TNC2 user types.
- **Host NMEA:** already arrives through `position_nmea(..., false, ...)`. With §3's rules it sets `src = host`.

### 8. Consumers

| Consumer | Code | Change |
|---|---|---|
| WhatsPac | WHATSPAC-PLAN phase 4, `aprs_wps.c` (planned) | `clock_unix()` / `clock_unix_ms()` for stamps; refuse to send when 0. The `ue` self `ls` goes through `clock_set(ls, rx_ms, CLOCK_SRC_NETWORK)`. Answers WHATSPAC open question 3: ship with this service; GPS and network are just sources |
| Status bar | `ui_screens.c` `draw_top_as` | None: no clock there (user decision) |
| APRS station list | `ui_aprs.c` lines 680 and 766 (`heard_ms`, "20s ago" via `ui_sb_age`) | Optional: past an hour, show the local time (`clock_unix_at(heard_ms)`). The records keep their `ms`; the conversion happens when drawn. The list is RAM-only, so every stamp is from this power cycle |
| APRS messages and Chat | `aprs_msg_t.ms`, `aprs_chat_t.ms` (`core/aprs/aprs.h`); `ui_menus.c` 1060, 1279; `ui_aprs_chat.c` | Same: the time of day in the message view and the Chat log |
| Activity / last heard | `ui_screens.c` 2434 (`act_station.heard_ms`, patch 0089), the digipeater log (`aprs_digi_log_t.ms`) | Same, optional |
| Terminal / Monitor | `core/pkt/pkt_term.c`, `core/ui/ui_packet.c` | Optional `hh:mm` before monitored frames (as a TNC2's MSTAMP), off by default |
| Mail | `core/pkt/pkt_mail.c` (`date[8]` "07-Dec" comes from the BBS's list) | Nothing needed. The BBS stamps messages |
| APRS beacons | `core/aprs/aprs_fmt.c` 178 sends `!`/`=` (no timestamp); received `/` and `@` skip their 7-character stamp (594) | No change planned. Timestamped beacons stay out |
| Crash log | `core/crash` (`uptime_ms`) | Optional: `unix` next to it |
| DMR GPS / LRRP fallback (RTC-PLAN step 7) | `CONFIG_DMR_GPS=n`, `CONFIG_DMR_LRRP=n` in PACKET/P | Not for PACKET/P; upstream only |

## Cost and power

- **Flash** (estimates, measured at each phase against the 539,404 B baseline):
  - driver and codec: about 700 B
  - clock service, civil maths and the GPS policy: about 1.2 KB
  - debug link command, view and the CPS case: about 600 B
  - UI (the group, the Set time and Time zone pages, the DST rules): about 1.6 KB
  - strings: about 300 B
  - **total about 4.4 KB** of the 361,716 B free
- **RAM:**
  - the clock state, about 48 B, plus the candidate GPS copy, about 24 B
  - `settings_t` +4 B (Phase 5: +8 B) in `live` and in each copy the settings code keeps
  - total under 200 B of the 102,808 B free. No new task.
  - Stacks: `clock_poll` runs on `startup_task` (640 words) and its I2C code is shallow. `clock_nmea` adds a short
    copy on the GPS task (384 words). `tests/hil/test_task_stacks.py` re-checks both.
- **CPU and power:**
  - No new timers or wake-ups. The housekeeping loop (100 ms) and the UI refresh (1 s) already run.
  - At boot: one RTC read plus at most 12 second-edge reads, about 100 µs each.
  - After that: an RTC read every 10 min, and a write only on a set.
  - While the radio is off, the RTC runs from the coin cell (or the main battery: check H4). The firmware leaves the
    alarm and its interrupt off, so it adds no drain.
  - GPS is the only real power item, and the clock never turns it on.

## Phases

Each phase is one patch, made with `tools/mkpatch.sh` in `build/rf`. **Patch numbers are shared across branches: the
next free is 0102** (WHATSPAC-PLAN cites 0101 as the highest), so check every branch's highest before each
`mkpatch.sh`.

### Phase 1, patch 0102-rtc-hrc7000: driver, debug link, minimal service

- Files:
  - `hal/hal_rtc.h`, `hal/board.h` (`.rtc`)
  - `platform/hrc7000/rtc_hrc.{c,h}`, `rtc_hrc_codec.c`
  - `boards/dm32/board.c` and `boards/dm1801pro/board.c` (`.rtc = &hrc_rtc`)
  - `config/features.mk` (`CONFIG_RTC`), `tests/hil/features.toml`, the other boards' `config.mk` (`BOARD_NOT_WRITTEN
    += RTC`), `boards/*/board.toml` notes as needed
  - `core/time/clock.{c,h}`, `core/time/civil.{c,h}`: `clock_init`, `clock_poll`, `clock_now`, `clock_set` with
    sources rtc/host only
  - `core/app/app.c` (init and poll), `core/debuglink/debuglink_clock.c`, `debuglink_proto.h`, `debuglink.c` dispatch,
    the view section, `tools/rfoundry_debug.py`
  - `docs/spec/debuglink.md` 3.31, `hardware-dm32.md` 3.3 (the 0x07 line, the epoch, VSTAT behaviour), `radio-features.md`
    5.6
- Tests:
  - host: `rtcHrcTest`, `clockTest` (civil part), `debuglinkTest` (the CLOCK ops)
  - image build with zero warnings
- **Then the user's hardware checks H1-H4, H6 and H9 (below).** They settle whether `backed` is true before any UI
  depends on it.

### Phase 2, patch 0103-clock-sources: GPS/host NMEA policy, CPS, network entry point

- Files:
  - `clock.c`: anchor and ms, `err_s`, §3's validation and write rules, re-anchoring, wrap handling,
    `CLOCK_GPS_LATENCY_MS`
  - `core/position/position.c` (`clock_nmea` call)
  - `core/cps/cps_openfw.c` (`C` 6 7)
  - optional `DAYTIME` (`pkt_term.c`, `aprs_host.c`)
  - `docs/spec/position.md` (NMEA also sets the clock), `open-firmware-cps.md` (option 7 on HR_C7000)
- Tests:
  - host: `clockTest` policy cases
  - HIL: `tests/hil/test_clock.py` cases 1-5, `test_cps.py` option 7

### Phase 3, patch 0104-clock-ui: Settings > Clock (zone, daylight saving, set time), translations

- Files:
  - `settings.h` and `settings.c` (+4 B), `ui_svc.h` (`UI_SET_CLOCK_*`), `ui_svc_storage.c`
  - `ui_menus.c` (group, rows, the Set time and Time zone pages), `core/time/civil.c` (the DST rules)
  - the four `.po` files
  - `tests/host/sim/ui_sim.c` tokens `clock:2026-12-10T14:05:30Z,gps`, `clock:none`, `tz:60`, `dst:eu|us|off`
  - `settings-store.md` 3
- Tests:
  - host: `settingsTest`, `clockTest` DST cases (both changes, both rules, the hour that repeats and the one
    that's skipped), `uiFlowTest` (the group reachable, the digit keys unchanged), `tools/i18n.py`
  - screenshots
  - HIL case 6

### Phase 4, patch 0105-clock-in-lists: time of day in APRS lists, messages, Chat, activity

- Only what the user picks from §8's optional rows.
- Tests: `aprsTest` or `uiFlowTest` for the formatting, and screenshots.

### Phase 5, patch 0106-clock-drift: the drift estimate and correction

- Only if B7 measures more than about 5 ppm.
- Tests: `clockTest` drift cases, and B7 again.

### Phase 6 (optional): monitor timestamps

As the user decides.

Each phase ends with:

- `./test.sh`, with `tools/ci.sh` `RF_TESTS` extended by `clockTest rtcHrcTest`
- `./build.sh`, then the size lines compared with the table above
- `./test-image.sh`
- a radio build for the user to flash: `./flash.sh`, or the stubtool path in `docs/BUILDING.md`

## Tests

### Host tests (`build/rf/tests/host`, on the VM in the packetp-dev container)

**`clockTest.c`** (new; `core/time/*.c`, a fake `hal_millis`, a fake `hal_rtc_t`):

- **Civil maths:**
  - a round trip for every day from 1970-01-01 to 2149-06-06 (day 65,535)
  - 2000-02-29 (leap), 2100-02-28 → 2100-03-01 (not leap)
  - 2038-01-19 03:14:08 (past int32)
  - `clock_split` with zones -12:00, -03:30, +05:45, +14:00 across midnight and the year end
  - `clock_fmt_hm` gives `00:00`, `09:05`, `23:59`
- **Anchor:**
  - `clock_unix_ms` is monotonic across a `hal_millis` wrap (fake ms from 0xFFFFF000)
  - re-basing every hour
  - `clock_unix_at` for a stamp before and after the anchor
- **GPS policy**, with scripted RMC streams through `clock_nmea` and `clock_poll`:
  - status V sentences are ignored
  - dates 1980, 2080 and 2006 are rejected, and so is a date below the build floor
  - a single odd sentence among good ones changes nothing
  - an invalid RTC is written at the first pair
  - an 18 s offset is held for 15 min of fix, then written; a 2 min offset is written after 3 checks; a 1 s offset is
    never written
  - small corrections at most every 6 h
  - Sync from GPS off ignores all of it
  - host NMEA gives `src = host`
- **Precedence:**
  - user, then gps, overrides; network doesn't override a fresh RTC but does replace "no time"
  - a CPS set writes the RTC on the next poll, on the second edge (fake sleep)

**`rtcHrcTest.c`** (new; `rtc_hrc_codec.c` against a fake RTC register file behind the ops table, with a seconds
counter that can tick between reads):

- encode and decode at day 0, 1, 20,000 and 65,535; H/M/S range checks
- the load sequence is exactly VSTAT 0 → LOAD_S..LOAD_D_H → CCR 0x06 → CCR bit 2 polled → VSTAT 1
- a torn read (S rolls over 59 during the read) retries and returns the later time
- a bus that times out gives false and an error count, never a hang
- `rtc_start` with VSTAT 0 soft-resets (0x17 0 then 1) and reports "not set"; with VSTAT 1 and a day below the floor
  it reports "not set" too

**Existing tests extended:** `settingsTest` (544 B; an older 540 B record reads fmt off, tz 0, sync on),
`debuglinkTest` (the CLOCK ops and the view keys), `uiFlowTest` (Settings > Clock, the Set time entry, the toast,
unchanged group keys).

### Screenshots (`uiSimPkt`, on the VM)

The pattern is the scratchpad's `simrun.sh` and `simpkt.sh`: tar `build/rf` to a `/root/<task>` dir, build
`uiSimPkt` in the packetp-dev image, run `--script`, and copy the PNGs back. Render at `--geom 220x310` (the radio's
safe area), and at 240x320 for the docs. Shots for `docs/screens/`:

- `clock_settings.png`, `clock_set_time.png`, `clock_tz.png`: the group and its two pages
- `clock_set_time_none.png`: `clock:none`, the Set time page saying "No time"
- `clock_set_time_dst.png`: `clock:2026-07-10T13:05:30Z,gps tz:0 dst:eu`, showing 14:05:30

### HIL (`tests/hil/test_clock.py`, plus a PACKET/P bench run; flashing and the radio are the user's)

1. `clock set now` through the debug link. GET matches the host within 1 s. REBOOT, then GET again: `src = rtc`,
   within 1 s.
2. `clock clear`, then REBOOT: `clock.valid=0`, and the Set time page says "No time".
3. `C` 6 7 with the host's time (`test_cps.py` style): `src = cps`, RTC written (`clock.rtc_writes` +1).
4. Host NMEA (`DL_APRS_OP_NMEA`) with a scripted RMC A stream an hour off: the RAM time follows after 2 sentences,
   and the RTC is written after the 3 checks. A V stream changes nothing.
5. Second-edge phase (B3): after a set, `clock.edge_ms` on the next boot, against the set's phase, says whether a load
   resets the RTC's divider.
6. UI: Settings > Clock: a zone and EU daylight saving through KEY injection. A screenshot (or
   `tools/screencap.py`) of the Set time page shows host UTC + zone + DST.

## Hardware checks only the user can do

These need the Phase 1 image on the radio. I won't flash, open ports on or touch the radio. Use radio 1 (USB0) or
radio 2 (USB1) as usual. The PC's clock should be NTP-synced.

- **H1. First look.** Not possible on radio 1 any more: with VSTAT clear, the first start of the 0102 image reset the
  RTC (as designed) before it could be read. 2026-12-10: after that start every register read 0 but SOFT_RST_N (1)
  and `rtc.errors=0`, so the bus works. For a stock radio's registers, read them before the first start of this
  image (a build with `rtc_seq_start`'s reset left out).
- **H2. It counts.** `clock set now`, then `clock` twice 60 s apart. Expect a difference within 1 s of the host's
  each time. **Passed 2026-12-10, radio 1:** set at 21:41:04 UTC, the RTC's registers read back the same with run and
  VSTAT set; 76 s later within 1 s of the host. After a restart (16 min on) `clock.src=1` (from the RTC), 0.1 s from
  the host. Whether the main battery or the coin cell kept it is H4's question.
- **H3. Off with the battery on.** Switch the radio off with the knob, battery fitted, for at least 10 minutes.
  Switch on, then `clock`. Pass: `rtc=valid`, within 2 s of the host.
- **H4. Battery removed.** Take the battery pack off for 10 minutes, then again overnight. Refit, switch on, then
  `clock`. This is the coin-cell test. Read the result like this:
  - valid and right: the cell holds.
  - `not_set` (VSTAT lost): no cell, or a dead one.
  - valid but showing the time it was switched off: the cell keeps the registers but the crystal doesn't run on it.
  - valid but wrong by a big amount: note it, and send the `clock raw` dump.
- **H5. Optional, your call:** if the radio is ever open, look for the coin cell (or a supercap) and note its type.
  It isn't needed for the plan.
- **H6. The stock firmware.** Does the DM-32's stock firmware show or set a clock? If it does, and switching between
  stock and PACKET/P matters to you: set a known time in stock, flash PACKET/P, and send `clock raw`. That gives the
  stock epoch. If you never go back to stock, skip this.
- **H7. Drift.** After H2, leave the radio for 24-48 h (on or off). `clock` reports the offset. More than
  about 0.5 s a day (about 5 ppm) is the case for Phase 5.
- **H8. GPS, when a fix is possible.** Outdoors, with Settings > Location > GPS on: `clock` should change to
  `src=gps`. `clock.gps_offset_s` against the NTP host gives `CLOCK_GPS_LATENCY_MS`. This is blocked until the DM-32
  gets its first GPS fix (an open item in `board.toml`).
- **H9. Flashing keeps the time.** `clock` before and after a normal `./flash.sh` (or the stubtool path). The
  time should continue: the bootloader and the stub shouldn't touch I2C2.

## Decided (user, 2026-12-10)

- 24 h only, with a time zone and daylight saving (Off / EU / US) as settings.
- The GPS is never woken just for the time.
- No clock in the status bar or on Home.

## Open questions for the user

1. **Scope.** Keep it in PACKET/P's patch series, or shape Phase 1 for upstream RadioFoundry? The `CONFIG_RTC` switch
   touches every board's `config.mk`. A PACKET/P-only patch could build the driver for dm32 alone and skip the switch,
   at the cost of `tools/boards.py check` disagreeing.
2. **Optional consumers** (§8): which of the time-of-day displays, `DAYTIME` and the monitor timestamps do you want?
3. **RAM headroom.** The planning build reported 102,808 B free (with the 33,280 B RTOS heap), which doesn't match the
   25.9 KB in CONNECTED-PACKET-PLAN. Check how each was counted before WhatsPac's buffers rely on either.

## Code taken from elsewhere

None is proposed. The civil-date conversion is written fresh (the well-known days-from-civil method; Howard Hinnant's
published algorithms are public domain, so nothing needs listing in `docs/BORROWED.md` either way). No GPL source
(pdn-soundmodem, QtSoundModem, MMDVM) is involved. The register facts come from the HR_C7000 documents (not committed)
and RadioFoundry's own specs.
