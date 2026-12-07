# RTC and event log

The bridge keeps a Unix-seconds clock and a 12-event journal for a Linux host
that needs freshness timestamps and an explanation for unexpected reboots.

## Time source

- ERTC uses `HEXT/32`, `DIVA=124`, `DIVB=1999`: 8 MHz / 32 / 125 / 2000 = 1 Hz.
- `REG_RTC_UNIX` (`0x53..0x56`) accepts Unix seconds as a 32-bit little-endian
  value in the range 2000-01-01 through 2099-12-31.
- `REG_RTC_STATUS` (`0x57`) reports set/valid/HEXT/stale/error state.
- The ERTC backup domain preserves the calendar and set marker across WDT and
  software reset. Full power loss clears it; timestamps then use uptime.
- If HEXT disappears, the last synchronized time is extrapolated with the
  DWT-based millisecond timebase and marked stale until the calendar can be
  read again.
- A four-byte RTC read uses one latched snapshot, so it cannot mix two seconds.
- Calendar reads reject impossible dates, including February 29 in non-leap
  years and day-of-month values above the month length.

The RP2040 tester requests time at startup with `TIME?`. The host answers with
`T<unix-seconds>\n`; the tester writes the bridge RTC before starting its normal
boot suite. `tools/bench.ps1` automates this exchange with the Windows host UTC
clock. The short `rtctest` command checks advancement, byte consistency, manager
recovery and reset persistence.

## Reading the log

Write a byte offset to `REG_LOG_OFFSET` (`0x58`), then read three bytes from
`REG_LOG_DATA` (`0x59..0x5B`). Repeat for offsets 0..255. A Linux client should
read the whole blob, validate its header CRC, then decode records.

The blob lives in `.noinit (NOLOAD)`: it survives WDT/software reset but not
power loss. A bad magic or CRC causes the bridge to format an empty log.

### Header: 32 bytes

| Offset | Size | Meaning |
|-------:|------:|---------|
| 0 | 4 | magic bytes `45 54 56 31` (`ETV1`) |
| 4 | 2 | format version, `2` |
| 6 | 2 | record size, `18` |
| 8 | 2 | total capacity, `12` |
| 10 | 2 | valid record count |
| 12 | 2 | critical-ring next-write index |
| 14 | 2 | fault-ring next-write index |
| 16 | 4 | monotonically increasing event sequence |
| 20 | 4 | timestamp of the newest event |
| 24 | 2 | CRC-16/CCITT-FALSE over the blob except bytes 24..25 |
| 26 | 1 | manager reset-loop counter |
| 27 | 1 | critical-ring count, capacity 8 |
| 28 | 1 | fault-ring count, capacity 4 |
| 29 | 1 | reserved |
| 30 | 2 | padding |

Records start at offset 32. Critical records use indices 0..7; I2C-fault records
use indices 8..11. For either ring, the oldest index is
`(head + capacity - count) % capacity`.

### Record: 18 bytes

| Offset | Size | Meaning |
|-------:|------:|---------|
| 0 | 4 | Unix seconds when RTC is set, otherwise uptime seconds |
| 4 | 4 | uptime seconds |
| 8 | 1 | event type |
| 9 | 1 | manager state (`REG_MGR` without the pause bit) |
| 10 | 1 | reason |
| 11 | 1 | reset-cause health bits |
| 12 | 2 | manager cycle |
| 14 | 2 | repeat count for coalesced identical events |
| 16 | 2 | CRC-16/CCITT-FALSE over record bytes 0..15 |

Event types: `1` power-on, `2` WDT reset, `3` software reset, `4` manager stall,
`5` manager soft recovery, `6` requested system reset, `7` I2C fault. Type `8`
stores manager-stall hardware detail: state=`sensor.phase`, reason=`TMR1.ISTS`,
reset=`TMR1.CTRL1`, cycle=`TMR1.CNT`, repeat=`TMR1.PR`. Type `9` stores DMA
detail: state=`TMR1.RPR`, reason=`DMA3.CTRL`, reset=`DMA4.CTRL`, cycle=`DMA3.DTCNT`,
repeat=`DMA4.DTCNT`. Type `10` stores the manager state packet: state=`ow_active`
plus the started flags, reason=`0`, reset=`read_pos` (low nibble device, high
nibble sensor), cycle=packed sensor phase/stage and EEPROM phase/mode, and
repeat=`ow_hal_reprog_count()` (TMR1 reprogrammed while active). Types 8, 9 and 10 never
coalesce, so each stall keeps its hardware snapshot. Their repeat field is
hardware payload and may be zero; it is not an event count. Reasons for types
1..7: `1` timeout, `2` repeated stall, `3` BUSERR, `4` ARLOST, `5` OUF.

I2C errors only set pending counters in `i2c_poll_frame()`. The main loop drains
them while idle. Identical errors are coalesced into one record with a repeat
count. Critical and fault rings are separate, so bus-noise bursts cannot evict
power-on, reset or manager-recovery records. CRC uses a 256-entry table.

## Manager watchdog

Production firmware considers a manager operation stalled after 2 seconds
without internal progress. In `MGR_WAIT` the limit is 8 seconds, because that
state only arms a 200 ms inter-cycle delay and a still-active 1-Wire pass
would otherwise hold it forever. Progress includes driver phase, search
bit/ROM count, read index, EEPROM phase and publish phase, not only `REG_MGR`
or `REG_CYCLE`.
It logs the stall, cancels TMR1/DMA and strong pull-up, reinitializes the 1-Wire
drivers, and restarts search. Three stalls within 60 seconds request a system
reset. Any internal progress clears the reset-loop counter. `DIAG_BUILD` leaves
this watchdog off for debugging.

`CMD=8` clears both the journal and pending deferred I2C events at the next idle
dispatch. Fault code `10` (after the `0xA5` unlock) forces a manager stall, and
code `11` logs a system reset and then requests a software reset, for RTC
persistence tests.
