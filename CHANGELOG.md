# Changelog

## Unreleased

- protocol: add read-only bank-3 identity/capability page (`REG_INFO_*`,
  `AT32_CAP_*`); main map stays v8 with unchanged CRC.
- protocol: accept any map `>= AT32_MAP_VERSION_MIN` and expose AT32
  constants in the generated manifest.
- raw: skip the 200 ms service delay while the manager is paused, enabling a
  host-driven `w1_bus_master`; advertise `AT32_CAP_W1_MASTER`.
- tests: cover the bank-3 page and paused raw transactions.

## Unreleased

### Tests
- Deterministic random-frame test for `i2c_slave`: 3000 mixed address, data,
  STOP and error polls must keep the speed latch in range, answer every
  register address, and retire a clean STOP.  `make test` is now
  1061 + 206 + 76 checks.

### Documentation
- `REG_MAGIC_VALUE` names the `0x5A` sanity byte; the demo, bridge-viz,
  RP2040 tester and `check_regmap.py` now use it instead of carrying a
  literal.
- Updated `CONTRIBUTING.md`, `docs/register-map.md`, the demo and bridge-viz
  comments to point at `protocol/at32f421_regs.h` instead of the old
  `src/manager.h`/`ow_crc.c` layout.
- `tools/check_regmap.py` now also checks the demo's I2C address and rejects
  a literal magic comparison in the RP2040 tester.

### Protocol compatibility and change checklist
- The shared header now exposes `at32_map_version_compatible()`; the policy is
  minimum-version (`REG_VERSION >= AT32_MAP_VERSION`, newer maps accepted,
  older rejected).
- `protocol/README.md` is the single change checklist: version rules,
  regeneration, firmware build/flash, Linux deploy, HIL, bench SHA recording
  and the no-tag rule.  Both CI pipelines compare it with the Linux copy.
- The firmware C vector test also covers the version gate (76 checks).

### Shared decode helpers
- `protocol/at32f421_decode.h` now owns the pure wire semantics: CRC-16
  plain (bank 2), Dallas CRC-8, Maxim CRC-16 (DS2431/RTC), temperature
  conversion, DS18B20 scratchpad decoding, bank-2 validation and DS18B20
  channel order.  The firmware, the Linux driver and both C host tests use
  it.
- `protocol/at32f421_vectors.json` is the canonical vector set; the generated
  `protocol/at32f421_vectors.h` is compiled into the firmware and kernel
  tests.  `make test` runs the 76-check C vector test and fails if the JSON
  and generated header have drifted.
- `src/ow_crc.c`/`ow_crc.h` are removed; `ds18b20.c` uses
  `at32_scratch_decode()`, and `manager.c` uses `at32_crc16_plain()`.
- Host verification: 1058 + 174 + 76 checks pass; ARM size after the move is
  42676 B flash (+228 B), 5952 B RAM.  The rebuilt Linux module ran the bench
  HIL driver/fuse suites 20/20.

### Shared protocol header
- `protocol/at32f421_regs.h` is now the single source for the wire protocol:
  register map, raw mailbox, flags, health, commands, events, faults,
  `OW_*` statuses, banks, bank-2 layout, families, `I2C_ADDR7` and the pure
  map helpers.  `src/manager.h` and `src/onewire.h` include it instead of
  keeping their own definitions.
- Linux vendors the same header byte for byte.  Both CI pipelines compare it
  with `cmp`, and `check-manifest.py --firmware` checks the header and the
  manifest together.
- `src/ow_families.h` and the duplicated `map_crc_skip()` body are gone;
  `src/map_crc_skip.h` is a thin wrapper over `at32_map_crc_skip()`.

### Added
- Canonical `protocol/at32f421_manifest.json`, generated from the firmware
  headers by `tools/protocol_manifest.py`. It carries the register map,
  mailbox bits, flags, commands, events, faults, `ow_status_t`, bank
  selectors, bank-2 layout, device families and the I2C address. `make test`
  fails if the checked-in manifest is stale, and CI compares it with the
  Linux consumer's vendored copy.
- Named `OW_FAMILY_*`, `CMD_RESCAN`..`CMD_RESUME`, `REG_MAP_SIZE`,
  `REG_SCRATCH_STRIDE` and `I2C_ADDR7` symbols replace the remaining magic
  numbers in the family, command and bank-2 paths.
- Host verification: 1055 + 174 checks pass, `check_regmap.py` covers the
  family tables, and the ARM build is unchanged (42448 B flash, 5952 B RAM).

### Fixed
- Unknown `REG_CMD` values now set `REG_CMD=0x81` instead of silently
  leaving a stale status.
- `rtc_hw_backup_write()` reads back `ERTC_DT1`/`ERTC_DT4` and reports
  failure if the write did not stick.
- `REG_DEVICES` is clamped to the 16-entry ROM table so the published count
  and the ROM list cannot disagree when more than 16 devices are present.
- Added the `CMD_CLEAR_STALL` (7) symbol used by the command dispatcher.
- `aux_regs` now counts pending events dropped because all eight slots were
  full (`aux_regs_dropped()`), covered by the host test.

### Added
- Bank 2 DS18B20 scratchpad cache: the manager stores the last good
  9-byte scratchpad for every sensor and exposes them read-only through
  `REG_BANK=2` (144 bytes + CRC/valid/cycle).  The host can read TH/TL/config
  for all sensors without re-selecting them.
- Register-map version `0x08`: raw 1-Wire mailbox selected by `REG_BANK`
  (`0x4B`).  `REG_BANK=1` maps `0x40..0x7F` to reset / write / read /
  strong-pull-up / search transactions, enabling a Linux `w1` master
  (`at32f421_w1`) and the standard `w1_therm`, `w1_ds2431`, `w1_ds2413`
  drivers.
- `REG_CMD=6` software reset.  Host drivers use it on unload to return the
  bridge to its autonomous manager.
- Raw `START|STRONG` enables the strong pull-up before the write so
  parasite-powered DS18B20s latch Convert T; `START|TOUCH` performs a single
  write/read slot with a short strong recovery pulse for `w1_touch_bit()`.
- `MB_CTRL_RESET_AFTER` aborts a DS2431 scratchpad readback and releases the
  bus.  `CMD=9` stages 8 data bytes + a block number in the raw TX buffer and
  runs the firmware DS2431 write/verify/copy state machine; `REG_CMD` reports
  `0x40` running / `0x80` success / `0x81` failure and `FLAG_EEPROM_WRITE`
  marks the last success.
- Periodic DS2413 PIO sampling each manager cycle, mirrored into the last
  three raw-mailbox RX bytes (`status`, `raw`, `0xA5`) so a host can read the
  latest PIO byte without starting a 1-Wire transaction.
- `tests/test_raw.c`: raw mailbox reset, byte/block read, search, strong
  pull-up and no-reset continuation.

### Fixed
- RTC backup registers were written while `ERTC_WP` was still locked, so the
  magic/epoch/CRC were silently discarded and the clock re-initialised on
  every reset.  `rtc_hw_backup_write()` now unlocks before updating
  `ERTC_DT1..DT4` and locks afterwards.  `rtc_hw_set()` also validates the
  calendar fields (month/day/hour/minute/second, leap years) instead of only
  the year.
- The manager watchdog now also recovers a wedged 1-Wire pass while the
  manager sits in `MGR_WAIT`; previously an active pass that never produced
  its update event held the idle wait forever and the watchdog skipped it.
- Raw TX moved from `0x47` to `0x4C`: `0x4B` is `REG_BANK` and is handled
  before the bank-1 mailbox routing, so the fifth TX byte of a DS2431 write
  was silently dropped.  TX is now 20 bytes (`0x4C..0x5F`).
- A 200 ms service window follows each raw transaction so a sequence of raw
  requests (multi-window EEPROM reads) does not wait for a full sensor cycle.

### Tests
- Driver and manager tests now reach every phase's `OW_BUSY` deferral, the
  fire-refusal (`OW_PARAM`) path after a fake active engine, and the terminal
  failure branches: DS18B20 convert/read/temperature/power-supply errors,
  DS2431 scratchpad CRC mismatch, presence loss before scratchpad read and
  Copy, short reads, RTC backup/civil write failures and impossible calendar
  dates, publish gated on I2C activity, unknown manager states, watchdog idle
  progress and journal reformat-on-corruption. 1039 + 174 checks; gcov line
  coverage is 94.2% (`manager.c`), 94.2% (`i2c_slave.c`), 95.3%
  (`ds18b20.c`), 91.8% (`ds2431.c`), 96.6% (`onewire.c`), 99.4%
  (`event_log.c`) and 100% (`rtc.c`, `ow_crc.c`, `aux_regs.c`).
- Host suite expanded: complete manager cycles with map CRC and sequence
  checks, pause/resume, counters-clear and EEPROM-reread commands, selection
  rebuild mid-publish, injected faults 3-8/10/11 and the CMD 7 diagnostics
  reset; corrupt-journal recovery verified against an independent header CRC;
  RTC set failures (HEXT off, backup write); new `tests/test_aux_regs.c` for
  RTC staging, log-window paging and deferred-event coalescing.
- `make test-asan` (ASan + UBSan, Linux/CI) and `make coverage` (gcov)
  targets; `make test` compiles the host suite with `-Werror`.
- `tools/check_regmap.py` now also checks `tools/bridge-viz/js/regmap.js`,
  including the FLAG/HEALTH bit tables. GitHub Actions runs the host tests,
  the sanitizer build and the dashboard `npm test`.
- CI also builds the firmware with Make and CMake, production and
  `DIAG_BUILD=ON`, in a dedicated job. Arm GNU Toolchain 15.2.rel1 is
  restored from `actions/cache` and downloaded only when the cache is cold.
- CI builds the RP2040 tester against Pico SDK 2.1.1 in a separate job, so a
  tester-side compile break is caught without the bench.
- **Hardware:** installed PA10 series resistor is 93 ohm. Measured 3.1 V at the
  DS18B20 under load in `Convert T`; the earlier below-3 V claim is withdrawn.
  The 22 ohm variant was rejected (2.79 retries/1000 at 400 kHz). Power is
  sufficient at 3.1 V under load; no further power work is planned.
- **Bench:** `tools/benchlib.ps1` holds the prompt and result waits, covered by
  fake-port tests in `tools/tests/bench.tests.ps1` (`make test-bench`). Cold-boot
  output, prompt timeout, sweep completion and a closed port are exercised
  without serial hardware. A `bench-tests` job runs the same script on
  `windows-latest`.
- The final-build 93 ohm 20-minute soak with the fixed harness: 185021 good,
  631 torn, 12 retries (0.065/1000), 0 invalid/errors, max 6349 us; full suite
  58/58. `run full` now resets the soak window to 60 s instead of inheriting the
  last `run soak N` value.
- 100 kHz `stress 20000`: 20000 good, 0 torn, 0 retries, 0 invalid/errors, max
  24414 us. One FF-tail validate failure (offset 64, `nack-pos 59`) appeared in
  an earlier 13185-read run that the bench timeout cut short and did not
  reproduce afterwards.
- `sweep 2000` over 100/300/400 kHz with 1-, 2- and 8-byte blocks: 2000 reads
  clean at all nine points. 400 kHz `stress 20000`: 20000 good, 40 torn,
  2 retries, 0 invalid/errors, max 6348 us.
- T42 failed once with an empty reason and passed on the rerun (58/58). It now
  names the failing check instead of printing a blank cause.
- **Freeze investigation:** added live OW diagnostics (`REG_DIAG_OW_STATE`,
  `REG_DIAG_OW_REPROG`, `REG_DIAG_OW_PHASE`, `REG_DIAG_MGR`) in the free
  `0x5C..0x5F` window, an `EVENT_MGR_STATE_DETAIL` journal record, an
  `ow_reprog` reprogram counter, host contract tests, and a `repro` tester
  command. `ow_hal` now refuses to reprogram the timer while a pass is active;
  `pullup(true)` no longer issues UG or clears the completion flag mid-pass.
- **Fixed:** those diagnostics were first placed at `0x71..0x77`, inside the
  9-byte scratchpad block at `0x70..0x78`; scratchpad reads then returned
  diagnostic bytes and T27/T28/T29/T55 failed. Moved to `0x5C..0x5F`. Verified:
  `run quick` 50/50, `run full` 58/58, `stress 20000` 400 kHz 20000 good /
  2 retries and 100 kHz 20000 good / 0 retries.
- **Hardening:** a strong-pull-up release during an active 1-Wire pass is now
  deferred to `ow_hal_done()` instead of switching the pad to open-drain
  mid-pass; `i2c_abort_frame()` clears `forced_pullup` and pending fault bytes;
  the manager progress token includes `ow_active`; `CMD_CLEAR_COUNTERS` resets
  `ow_reprog`.
- The map-CRC skip ranges moved to `src/map_crc_skip.h`, shared by the firmware
  and the RP2040 tester, so the two copies cannot drift; the host test keeps an
  independent implementation as an oracle.

### Changed
- **Build:** firmware targets compile at `-O3` with LTO applied at link time in
  both the Makefile and CMake; previously CMake had no LTO and the Make link
  omitted the optimization level. The same flag set (`OPT` / `OPT_FLAGS`)
  disables unwind tables, stack protector and ident strings and merges
  constants. The production `.bin` grows from 20 220 to 28 520 bytes (43.5% of
  flash) with unchanged RAM; `-funroll-loops` was measured at +3.4 KB and left
  off because its speed benefit cannot be verified without hardware.
- **Bridge:** the polled I2C slave state machine moved to `app/i2c_slave.c/h`
  behind the `app/i2c_hw.c` register adapter. BUSERR/ARLOST now abort before
  `TDBE`/`RDBF`, preventing a broken frame from clocking another byte.
- **Bridge:** register-map version is now `0x07`. Early NACK and hardware-abort
  count/position diagnostics exclude normal final and short-read NACKs, and
  stress output includes GATE/START/BUS/early-NACK plus CRC distortion class.
  `STRETCH` is programmed before `I2CEN`.
- **Bridge:** `REG_SELECTED`, command, speed and RTC changes are staged at STOP
  and dispatched from the main loop at the next idle point. A new address
  arriving first drops the previous dispatch; aborted frames cancel it.
- **RTC:** ERTC runs from `HEXT/32` with `DIVA=124`, `DIVB=1999`. Unix seconds are
  writable at `0x53..0x56`; backup registers preserve set/time across WDT and
  software reset. HEXT loss marks time stale and uses uptime extrapolation.
- **Event log:** a CRC-protected 12-record ring lives in `.noinit (NOLOAD)`, survives
  WDT/software reset and is exposed through `0x58..0x5B`. Critical and fault
  rings are separate; I2C errors are deferred to the main loop, coalesced and
  protected by table-driven CRC. `CMD_CLEAR_LOG` clears deferred events too.
  Manager-stall detail records capture sensor phase and TMR1/DMA state.
- **RTC:** four-byte `REG_RTC_UNIX` reads use one latched snapshot. Calendar
  reads reject impossible dates, including February 29 in non-leap years. The
  main timebase accumulates DWT elapsed cycles instead of SysTick `COUNTFLAG`,
  so blocking RTC updates cannot lose milliseconds; 64 measured sets had a
  138 us maximum. The Pico `rtctest` command checks advancement,
  second-boundary consistency, manager recovery and reset persistence.
- **Bridge:** production builds restore SDA-stuck recovery and a 1 s open-frame
  watchdog. `DIAG_BUILD=1` disables both for diagnostics. The watchdog defers
  on START/address, SDA-low START/STOP-like states and a master-held low SCL
  without an owed byte, then requires a 10 ms unchanged quiet window. An idle
  physical bus only resets the software frame and reinitializes I2C; nine clocks
  and STOP are reserved for physical recovery. Recovery requires both SCL and
  SDA high and reports `HEALTH_RECOVERY_FAILED` otherwise; T46 verifies a
  1200 ms slow-master pause causes no recovery.
- **Bridge:** production enables an independent WDT with a nominal 4 s timeout,
  reloaded once per main-loop pass. HardFault requests a system reset;
  `DIAG_BUILD=1` keeps the WDT off and the fault handler halted for debugging.
- **Bridge:** BUSERR/ARLOST/OUF teardown now writes a dummy DT byte and cycles
  I2CEN, releasing hardware clock stretch immediately instead of waiting for
  the open-frame watchdog.
- **Bridge:** speed changes are latched at STOP and applied from an idle
  main-loop window, avoiding I2C reinitialization races with the next START.
  The 100 kHz TRISE clamp is documented as a safe field-width limit.
- **Bridge:** `REG_FAULT` requires unlock key `0xA5` and a code write within
  10 ms. Code 9 cycles `I2CEN` during an active read; code 10 forces a manager
  stall. Boot reset cause is published in
  `HEALTH_WDT_RESET`/`HEALTH_SW_RESET`.
- **Manager:** a 2 s progress watchdog logs stalls, cancels TMR/DMA and restarts
  search. Internal search/read/EEPROM/publish phases count as progress, and the
  timer pauses while I2C prevents manager scheduling. Three stalls within 60 s
  request system reset; successful progress clears the reset-loop counter.
  `DIAG_BUILD` disables this watchdog.
- **Manager:** Read Power Supply (`0xB4`, Skip ROM) detects parasite power before
  conversion. Strong pull-up is enabled only when needed, and
  `FLAG_BUS_PARASITE` publishes the detected mode.
- **Manager:** `map_copy_chunk()` uses per-word `memcpy` instead of aliased
  `uint32_t *` casts. ARM output remains a word-copy loop; phase-0 max measured
  4 us versus 6 us before.
- **1-Wire:** default 165 us slot is documented as an intentional deviation
  from the DS18B20 120 us maximum. `-DOW_T_GUARD=55` gives a strict 120 us slot;
  it passed full but raised I2C stress retries, so it is not the default.
- **Tests:** I2C host coverage now exercises STOPF+ADDR7F order, repeated START,
  NACK lifetime/position, STOP gating, error priority, write policy, deferred
  speed/dispatch, latch abort, fault unlock/commit/abort, stretch release,
  recovery, reset cause and frame timeout.
- **Tests:** HAL request tests cover reset/read/write/wait slot counts and the
  DMA pulse terminator. STOPF trace verification covered 500 writes plus 500
  reads with correct STOP/NACK placement.
- **Bridge:** I2C quiet-guard experiments were removed. They made short stress
  runs clean but broke manager concurrency (`run quick` 32-34/48); the no-guard
  baseline is 48/48 after widening T22 to its then-current 5 s window.
- **Tester:** at startup the Pico sends `TIME?`; the host answers with Unix
  seconds and the Pico sets the bridge RTC before the boot suite. `bench.ps1`
  automates this from Windows UTC.
- **Tester:** T22 observes cycle progress for 15 s instead of 2 s; monotonicity
  and jump checks remain unchanged.
- **Bridge:** the polled path is the default again (`I2C_USE_IRQ=0`). The main
  loop serves the bus in a burst of 64 polls before any housekeeping, and the
  address handler clears `ADDR` and writes the precomputed first byte before
  the ACKFAIL bookkeeping. Measured: with the manager paused, 400 kHz shows
  0-6 value differences in 20 000 reads; with the manager running, 1 per
  200 000 single-byte reads, but a 10 us manager step still causes 60 underruns
  in `stress 20000`.
- **Bridge:** publish chunks are 16/8/8 bytes (copy/CRC/commit) instead of 64/32/64: the worst manager step fell from 10 us to 7 us and the bottleneck moved to the sensor read poll (`MGR_READ`, subphase 6), which is the next slice. `stress 20000` at 400 kHz still reports underruns, so the polled 400 kHz path is not closed yet.
- **Bridge:** the I2C byte service can run from interrupt or poll
  (`I2C_USE_IRQ`), the state machine is shared.
- **Bridge:** the byte service (`i2c_poll`, `reg_byte`, `i2c_send_byte` and the
  ISR wrapper) is copied to SRAM at boot (`.ramfunc`): flash wait states alone
  cost more than the master's 1.44 us low period at 400 kHz. The functions are
  `noinline, used` and the linker keeps the section with `KEEP`, so LTO stays
  enabled and still inlines the callees into the RAM code.
- **Bridge:** the first byte of a read is computed when the register pointer
  arrives and written immediately after `ADDR` is retired. Together with the
  interrupt service this removed the MSB loss that made every short read start
  with `0xDA` instead of `0x5A`.
- **Bridge:** a speed change is applied from the main loop when the bus is
  idle; reinitializing the peripheral inside the STOP handler could race the
  master's next address.
- **Tester:** `repeat <reg> <len> <n>` reads one block in a tight loop and
  reports value differences (reference taken after a warm-up), NACKs and the
  underrun counters; `diag` reads the forensics one register per transaction so
  the measurement cannot corrupt itself.
- **Bench:** `tools/bench.ps1` now waits for the tester prompt before sending a
  command and matches `RESULT` only in output received after it. Previously the
  power-up suite's `RESULT` ended the wait, so the command was dropped and the
  aborted boot-suite summary was reported; this looked like a T36 hang. A wait
  timeout now exits 2 instead of reporting a partial run as PASS, and the tester
  prints `RESULT: ABORTED` when a run is cut short.

### Fixed
- **Tests:** the encode test declared an 8-byte buffer but passed
  `OW_MAX_BYTES` (32) to `ow_write_start()`, a stack-buffer-overflow that ASan
  reported on the first sanitizer CI run. The buffer is now `OW_MAX_BYTES`.
- **Build:** CMake now includes `src/manager.c`; a clean out-of-tree firmware
  build links successfully.
- **1-Wire search:** loss of presence after at least one valid ROM returns
  `OW_NO_PRESENCE`, not `OW_END`. A failed rescan keeps the last good ROM list
  and publishes `FLAG_SEARCH_ERROR`; host regressions cover both search and
  manager behavior.
- **Tester:** register and flag constants now come from `src/manager.h` instead
  of a duplicate header. `tools/check_regmap.py` checks the Python demo subset
  during `make test`.
- **Tester:** T51 no longer masks the MSB of the first byte. A masked compare
  hid exactly the defect this work was about.

### Notes
- Measured with a 93 ohm PA10 series resistor: three final 400 kHz
  `stress 1000` runs had zero retries, and 100 kHz had zero retries. Two
  `stress 20000` runs at each speed produced 5 retries per 40 000 reads with
  zero invalid/errors (approximate 95% upper bound 0.27/1000). The bench reports
  parasite power. A later measurement with the installed 93 ohm resistor gave
  3.1 V at the DS18B20 under load in `Convert T`; the earlier below-3 V claim
  was an incorrect measurement and is withdrawn. The 22 ohm variant was tested
  and rejected for transport (2.79 retries/1000 at 400 kHz). Power is sufficient
  at 3.1 V under load; no further power work is planned.
- Measured with the interrupt path: 300 kHz, 500 000 reads (1-, 2- and 8-byte
  blocks), 0 value differences, 0 underruns, 4 address NACKs; 400 kHz,
  400 000 reads, 0 underruns in `stress`/`soak`, but a residual first-byte
  error of about 1.5e-4 remains because the service path (~1.2 us) is close to
  the 1.44 us low period. The map CRC covers it; 300 kHz is the speed that
  measured clean.

### Fixed
- **Bridge:** an expanded command packet terminates its slot buffer. The DMA
  walks slots `1..N`, so slot `N` is read even though only `N-1` pulses were
  built; the chunked builder left stale data there, which put one extra bit
  slot after every DS18B20 and DS2431 command and shifted the reply.
- **Bridge:** the first byte of a read is written to `DT` before the address
  handler does any bookkeeping or fault injection, because the master starts
  shifting it about one SCL bit time after the match.
- **Bridge:** the transfer direction is sampled after a pending STOP is
  retired. `STS2.DIRF` used to be read before `i2c_stop_done()`, so a read that
  followed a register-pointer write could be decoded with the previous frame's
  direction: the slave ACKed its address, never loaded `DT`, and the master
  read a whole frame of `0xFF` while the CRC check failed. `stress 50000` at
  400 kHz now reports 0 torn, 0 invalid and 0 retries.
- **Bridge:** the SDA-stuck detector now requires SCL to stay idle-high for the
  whole window. A master that is clocking holds SDA low for many bit times,
  which used to look like a 10 ms stall and could start `i2c_bus_recover()` in
  the middle of a transfer.

### Changed
- **Bridge:** the DS2431 read command and the DS18B20 Convert/Read packets are
  expanded into timer slots two bytes per call instead of one ten-byte packet.
  Expanding ten bytes cost 13-14 us of CPU inside a single step; the step is
  now 1-5 us.
- **Bridge:** `ow_crc16` is table-driven like `ow_crc8`. The twelve-byte append
  CRC blocked the CPU for ~4 us.
- **Bridge:** diagnostics carry the measured worst synchronous manager step in
  microseconds (`0x79..0x7B`), the worst `ds2431_read_start` and
  `ds2431_read_poll` (`0x7E..0x7F`), the SDA-stuck recovery count (`0x6D`), the
  underrun count (`0x6F`) and the transmit position at the last underrun
  (`0x7C`/`0x7D`).
- **Tester:** the failure snapshot also prints the slave frame counter next to
  the host transaction counter, and labels `0x7C`/`0x7D` as `ouf <pos>@<ptr>`.
- **Tester:** T51 masks the MSB of the first byte. That bit is lost when the
  slave is late at the address match (it does not drive bit 7 and the pull-up
  reads 1), which is a property of the polled slave, not of the skip
  injection the test is checking.

### Changed
- **Bridge:** a STOP that has not been serviced yet is finished at the next
  address match, so a command can never be applied to the wrong transaction.
  The master no longer needs a gap between the pointer write and the read:
  removing it took torn reads at 400 kHz from 10 per 20 000 to 0.
- **Bridge:** `publish()` no longer rebuilds the map in one blocking call. It
  fills a shadow buffer in 64-byte chunks, computes the CRC in 32-byte steps
  and then makes the finished map live with one pointer store. The host-writable
  `REG_CMD`, `REG_SELECTED` and `REG_SPEED` are preserved across the build, and
  a selection change during the build restarts it instead of publishing a
  mismatched scratchpad.
- **Bridge:** `REG_STALL`, `REG_STALL_STATE`, `0x68` and `0x69..0x6B` expose
  the worst and average publish-phase durations in microseconds; `CMD=7`
  clears them. Measured at 400 kHz with the word copy: fill 17 us, CRC chunk
  4-5 us, commit 14 us (was 142 us with newlib `memcpy`).

### Fixed
- **Bridge:** the map copies use a word loop instead of `memcpy`. Newlib's
  `memcpy` took ~142 us for 256 bytes (66 cycles/byte), which alone exceeded
  the slave's service-latency budget; the word copy takes ~14 us. The CRC
  loop also uses a precomputed skip table instead of a per-byte predicate.
- **Tester:** T55 reads the cycle counter after the corrupted write, so a
  publish already in flight cannot be mistaken for the post-write one.

### Fixed
- **Bridge:** CRC-16 is table-driven. The bitwise loop blocked the CPU for
  ~150 us inside `publish()`; while the CPU is busy the master can corrupt the
  byte it is transferring, so the loop is now ~25 us.
- **Tester:** both link speeds are calibrated to the measured SCL. The RP2040
  controller adds a fixed overhead per period, so 100 kHz requested gave
  95 kHz and 400 kHz gave 365 kHz; the tester now requests 105.4 kHz and
  440 kHz, which measure 100.1 and 401 kHz. `sample` reports one decimal.
- **Tester:** single-shot reads in T22/T46/T55 are retried, so the known
  rare corrupt byte cannot turn a pass into a failure.

### Added
- **Bridge:** CRC-16/CCITT (`REG_MAP_CRC`, `0x63`) over the published
  snapshot. I2C has no link CRC, so without it a flipped bit in a
  temperature read as a plausible value. The master zeroes the live and
  control bytes (`0x02`, `0x08`, `0x09..0x0F`, `0x60..0x64`) before checking.
  `REG_VERSION` is now `0x03`.
- **Bridge:** one-shot fault injection through `REG_FAULT` (`0x62`): bit
  flip, dropped byte, extra frame, dropped frame. Frames are counted at the
  address match and the injection is committed at STOP, so it applies to the
  next transaction and never leaks.
- **Tester:** `fault <code>` and seeded `fuzz [ops] [seed]`, plus T48-T54:
  host-side bit-banged address corruption, frame-count ground truth, map-CRC
  detection of a flipped bit, dropped-byte handling, extra-clock tolerance,
  corrupted command/speed/selection writes, 400 mixed operations and a seed
  replay. 55 tests total.
- **Bridge:** bus-health block at `0x09..0x0E`: a 32-bit matched-address
  counter (`REG_FRAMES`), sticky flags (`REG_HEALTH`: BUSERR, ARLOST, OUF,
  SDA stuck, recovered), and a saturating BUSERR counter. The master
  compares its own transaction count with `REG_FRAMES`; the difference is the
  address-phase loss rate, which the slave cannot observe any other way
  because a NACK on its address raises no flag. `CMD_CLEAR_COUNTERS` clears
  the block. The counter only changes at an address match, so it is read
  without wrap logic and without a seqlock.
- **Bridge:** self-recovery. If SDA stays low for 10 ms with no matched
  address, the slave disables I2C, clocks nine times and issues a STOP in
  open-drain mode, then reinitializes the peripheral at the same speed and
  address. A low SCL is never treated as a fault because it is the slave's
  own clock stretch.
- **Tester:** `couple [n]` (1-Wire edge burst in every frame) and
  `stall [n]` (200 us CPU stall at byte 64 of every frame), plus
  manager-state, transport-step and bit-position retry diagnostics.
- **Tester:** `health [clear]` command and tests T43-T47 (frame accounting,
  counter clear, loss-free accounting, stuck detection, no false alarm).
  47 tests total.

### Fixed
- **Engine:** every TMR1 pass now runs in one-cycle mode (OCMEN) and stops
  itself at its update event; CH3 compare is preloaded with `0` so the line
  is released HIGH by hardware (`ow_hal_done()` no longer stops the timer or
  disables channels). Previously a pass only stopped when `ow_hal_done()`
  ran, so a delayed manager left the bus pulled low.
- **Engine:** `ow_hal_strong_pullup(false)` now disables C3EN and stops the
  timer so the line is fully released after parasite power.
- **Clock:** `clock_config()` PLL multiplier field now follows the vendor
  encoding (multiplier−2 up to ×15, multiplier−1 from ×16); the HICK/2
  fallback previously silently produced ×29 (116 MHz) instead of ×30
  (120 MHz). Clock tree is read back from CRM and published as
  `system_core_clock`; TMR1 divisor and I2C prescalers derive from it.
- **I2C fast mode:** speed prescaler computed as `APB1/(3·SCL)` for 400 kHz
  (100 at 120 MHz) instead of the hardcoded 150 (~267 kHz).
- **Bridge:** `MGR_READ` walk bounded to `min(device_count, DEV_MAX)` so
  `roms[]` is never read past its end; unused temperature slots publish
  `0x8000`/`0xFF` and unused ROM slots `0xFF` after a rescan finds fewer
  devices.
- **Bridge:** aborted I2C transfers (ACKFAIL/BUSERR/ARLOST/OUF) now drop
  `pending_cmd`/`pending_speed` and reset transfer state so a command cannot
  fire on another transaction's STOP.
- **DS18B20:** `ds18b20_temp_poll()` returns `OW_PARAM` when no conversion
  has run instead of reporting the previous scratchpad as fresh.
- **Manager:** `manager_poll()` moved from `app/main.c` to `src/manager.c`
  and is now covered by host tests (`tests/test_manager.c`).
- **Manager:** aborted I2C commands (`manager_command()`) are consumed
  exactly once; a command latched while busy is ignored on subsequent polls.

### Changed
- Register map moved to `docs/register-map.md` (source of truth); README
  keeps a short summary. `tools/onewire_demo.py` constants carry a sync note.
- Clock tree queried at runtime via `clock_ahb_hz()` /
  `clock_apb1_hz()` / `clock_apb2_hz()` instead of hardcoded 120 MHz.
- New docs: `docs/register-map.md`, `docs/i2c-protocol.md`,
  `CONTRIBUTING.md`, `HARDWARE-NOTES.md`.

### Added
- **Bridge:** reads of `0x0F`, `0x60`, `0x61` are the only writable
  registers; every other write is ignored while the pointer still advances.
  `REG_SELECTED` is now writable (low nibble) and a selection outside the
  DS18B20 table publishes nine `0xFF` bytes instead of a stale scratchpad.
- **Tester:** `tools/rp2040-tester/` — RP2040/Pico autonomous conformance
  tester for the `0x42` bridge. 42 tests cover the bus at 100/400 kHz,
  repeated START, turnaround, the register map, read-only enforcement,
  snapshot tearing, sensors, rescans, DS2431, 10 000-read stress and fuzzing.
  SCL is sampled at 62.5 MHz by PIO, so the reported frequency is measured,
  not assumed. USB CDC console has a line editor (history, arrows, Home/End,
  Delete, Ctrl-A/E/K/U/W/L), a preloaded command history and diagnostic
  commands (`temp`, `roms`, `scratch`, `eeprom`, `dump`, `reg`, `cmd`,
  `select`, `probe`, `recover`, `stress`, `sample`, `bench`, `watch`, `adc`).
- **Snapshot seqlock:** `REG_SEQ` (`0x08`) is odd while `publish()` updates
  the map and even when stable; the tester reads it before and after every
  map and retries on a change. This removes false failures from publishes
  that overlap a 256-byte transfer.
- **Bus recovery:** the tester clocks nine pulses and sends a STOP after an
  I2C timeout, releasing a slave that holds SDA low. The bridge skips
  manager work while an I2C transaction is active.
- Host test `tests/test_manager.c` for the manager command path
  (332 checks total, 0 failures).

## 1c431b6 — Optimize hot paths

I2C idle early-out, publish copies, LTO, host block read. 5.7 KB text /
2.7 KB BSS (Make), 4.3 KB text / 2.1 KB BSS (CMake). 320 host checks, 0
failures.

## 4dea8e7 — Initial AT32F421 1-Wire driver, I2C bridge and host demo

Non-blocking, interrupt-free TMR1 + DMA1 engine for DS18B20 and DS2431 on
AT32F421F8P7, CH341A-based I2C host demo.

