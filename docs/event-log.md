# RTC and event log

The bridge keeps a UTC clock and a 14-event ring. Both are intended for a Linux
host that needs to distinguish stale data from fresh data and to explain unexpected
reboots.

## Time source

- ERTC uses `HEXT/32`, `DIVA=124`, `DIVB=1999`: 8 MHz / 32 / 125 / 2000 = 1 Hz.
- `REG_RTC_UNIX` (`0x53..0x56`) accepts UTC seconds as a 32-bit little-endian
  value in the range 2000-01-01 through 2099-12-31.
- `REG_RTC_STATUS` (`0x57`) reports set/valid/HEXT/stale/error state.
- The ERTC backup domain preserves the calendar and set marker across WDT and
  software reset. Full power loss clears it; timestamps then use uptime.
- If HEXT disappears, the last synchronized time is extrapolated with SysTick
  and marked stale until the calendar can be read again.

The RP2040 tester requests time at startup with `TIME?`. The host answers with
`T<unix-seconds>\n`; the tester writes the bridge RTC before starting its normal
boot suite. `tools/bench.ps1` automates this exchange with the Windows host UTC
clock.

## Reading the log

Write a byte offset to `REG_LOG_OFFSET` (`0x58`), then read three bytes from
`REG_LOG_DATA` (`0x59..0x5B`). Repeat for offsets 0..255. A Linux client should
read the whole blob, validate its header CRC, then decode records.

The blob lives in `.noinit`: it survives WDT/software reset but not power loss.
A bad magic or CRC causes the bridge to format an empty log.

### Header: 32 bytes

| Offset | Size | Meaning |
|-------:|------:|---------|
| 0 | 4 | magic bytes `45 56 54 31` (`EVT1`) |
| 4 | 2 | format version, `1` |
| 6 | 2 | record size, `16` |
| 8 | 2 | capacity, `14` |
| 10 | 2 | valid record count |
| 12 | 2 | next-write index (`head`) |
| 14 | 2 | padding |
| 16 | 4 | monotonically increasing sequence |
| 20 | 4 | timestamp of the newest record |
| 24 | 2 | CRC-16/CCITT-FALSE over the blob except bytes 24..25 |
| 26 | 4 | reserved; byte 0 is the manager reset-loop counter |
| 30 | 2 | padding |

Records start at offset 32. The oldest record index is
`(head + capacity - count) % capacity`.

### Record: 16 bytes

| Offset | Size | Meaning |
|-------:|------:|---------|
| 0 | 4 | Unix seconds when RTC is set, otherwise uptime seconds |
| 4 | 4 | uptime seconds |
| 8 | 1 | event type |
| 9 | 1 | manager state (`REG_MGR` without the pause bit) |
| 10 | 1 | reason |
| 11 | 1 | reset-cause health bits |
| 12 | 2 | manager cycle |
| 14 | 2 | CRC-16/CCITT-FALSE over record bytes 0..13 |

Event types: `1` power-on, `2` WDT reset, `3` software reset, `4` manager stall,
`5` manager soft recovery, `6` requested system reset, `7` I2C fault. Reasons:
`1` timeout, `2` repeated stall, `3` BUSERR, `4` ARLOST, `5` OUF.

## Manager watchdog

Production firmware considers a non-`WAIT` manager state stalled after 2 seconds
without a state or cycle change. It logs the stall, cancels TMR1/DMA and strong
pull-up, reinitializes the 1-Wire drivers, and restarts search. Three stalls
within 60 seconds request a system reset. A successful new cycle clears the
reset-loop counter. `DIAG_BUILD` leaves this watchdog off for debugging.

`CMD=8` clears the log at the next idle dispatch. Unlocked fault code `10` forces
a stall for recovery testing.
