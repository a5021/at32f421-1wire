# AT32F421 1-Wire bridge — I2C slave protocol

The bridge exposes a 256-byte register file as an I2C slave at 7-bit address
`0x42` (transmitted as `0x84` write / `0x85` read). The full register map is
in `docs/register-map.md`.

## Transaction rules

The I2C engine is polled (no interrupts) with clock stretching enabled. Every
superloop iteration calls `i2c_poll()`. `manager_poll()` runs whenever no I2C
frame is active; no quiet-time gate is used.

Stretching is enabled by clearing `CTRL1.STRETCH` (bit 7): the bit is
`NOSTRETCH`, as on STM32, so `1` disables stretching. The AT32F421 reference
manual V2.04 confirms this polarity.

On this part `ADDR7F` clears only after a `STS1` read immediately followed by a
`STS2` read; the generated code keeps those reads adjacent. `STOPF` clears by
reading `STS1` and then writing `CTRL1`.

### Write (master → bridge)

The master sends `[reg_addr, data_byte, ...]`. The first byte after the
address+W is the register pointer; subsequent bytes are written to consecutive
registers (pointer auto-increments, wraps at 0xFF).

Only `REG_SPEED` (`0x0F`), `REG_RTC_UNIX` (`0x53..0x56`),
`REG_LOG_OFFSET` (`0x58`), `REG_CMD` (`0x60`), `REG_SELECTED` (`0x61`),
`REG_FAULT` (`0x62`) and `REG_BANK` (`0x4B`) are writable at the top level;
writes to any other address are ignored and the pointer still advances.
`REG_SPEED`, `REG_RTC_UNIX`, `REG_CMD` and `REG_SELECTED` are staged at STOP
and dispatched from the main loop at the next idle point. A new address
arriving first drops that dispatch. An aborted transfer (BUSERR/ARLOST/OUF)
also discards it. `REG_FAULT` requires unlock key `0xA5` followed by one fault
code within 10 ms.

`REG_BANK` select is applied immediately. While `REG_BANK=1`, writes to
`0x40..0x7F` go to the raw 1-Wire mailbox instead of the normal register set,
so `REG_CMD` (`0x60`), `REG_SELECTED` (`0x61`) and `REG_FAULT` (`0x62`) are not
reachable as commands until `REG_BANK=0` is written. `REG_SPEED` and the RTC
registers stay writable because they fall outside the mailbox window.

### Read (bridge → master)

The master first writes the register pointer (a write transaction with no
data, or a combined write-then-read), then reads with address+R. The bridge
returns the register value at the pointer, auto-incrementing on each byte.

Use `REG_SEQ` (`0x08`) before and after a multi-byte read to observe a publish
crossing. Each frame uses one snapshot, so a changed counter alone does not
invalidate the payload; validate `REG_MAP_CRC`.

### Commands (`REG_CMD`)

| Value | Meaning |
|-------|---------|
| `1`   | Rescan the 1-Wire bus (search ROM) |
| `2`   | Re-read the DS2431 EEPROM block |
| `3`   | Clear cycle/error counters |
| `4`   | Pause the manager at idle |
| `5`   | Resume the manager |
| `6`   | Software reset (returns to the autonomous manager) |
| `7`   | Clear manager stall counters |
| `8`   | Clear the event log |
| `9`   | DS2431 block write: 8 data bytes + block number staged in `REG_RAW_TX` |
| `10`  | DS2413 PIO read; result in `REG_RAW_RX[0]` |
| `11`  | DS2413 PIO write; value in `REG_RAW_TX[0]` |

A command is queued if the manager is busy and runs when the current cycle
reaches its idle state; a later command overwrites a still-pending one.

### Raw 1-Wire mailbox (bank 1)

Write `REG_BANK` (`0x4B`) to `1` to map `0x40..0x7F` to the raw mailbox
described in `docs/register-map.md`.  Write `REG_RAW_TX_LEN`, `REG_RAW_RX_LEN`,
`REG_RAW_PULLUP`, the TX bytes and finally `REG_RAW_CTRL = START | mode`; poll
`REG_RAW_FLAGS`, read `REG_RAW_STATUS`/`REG_RAW_RX`, then write
`REG_BANK = 0`.
The mailbox runs while the manager is paused, which is how the Linux w1 master
uses the bridge.  Leave the I2C bus quiet during a long transaction: the slave
only advances its 1-Wire state machine between I2C frames.

### RTC and event log

Write Unix seconds to `REG_RTC_UNIX` and read `REG_RTC_STATUS`. The ERTC uses
`HEXT/32` and survives WDT/software reset. Read the 256-byte journal by writing
`REG_LOG_OFFSET` and reading three bytes from `REG_LOG_DATA`; the format is in
`docs/event-log.md`.

### Speed (`REG_SPEED`)

| Value | SCL |
|-------|-----|
| `0`   | 100 kHz (standard mode) |
| `1`   | 400 kHz (fast mode) |

The prescaler is computed from the actual APB1 frequency:
`APB1/(2·SCL)` standard, `APB1/(3·SCL)` fast (1:2 high:low). A speed change is
latched at STOP but applied from the main loop after 50 us of idle-high bus,
so peripheral reinitialization cannot race the next START. At 120 MHz APB1 the
100 kHz TRISE value clamps to 63, which encodes 64 APB1 ticks (about 533 ns at
120 MHz), still below the standard-mode 1000 ns maximum.

## Superloop timing

```
for (;;) {
    i2c_poll();                 // serve any pending I2C transaction
    if (!i2c_active()) {
        manager_poll();         // advance the 1-Wire state machine
    }
}
```

The 1-Wire manager runs a non-blocking state machine: reset, write, read,
DS18B20 convert, DS2431 read. Each operation is scheduled as a hardware pass
on TMR1+DMA and completes asynchronously; `_poll` functions advance the state
machine by waiting for the timer update flag.

The slave may be addressed again before it has serviced the previous STOP: in
that case the pending STOP is finished at the address match, so a command or a
speed change is always applied to the transaction that carried it. The master
therefore needs no gap between the pointer write and the following read.

## Slave service latency

The slave ACKs an address in hardware, so the master starts clocking whether
or not the CPU is ready. If `i2c_poll()` does not load the data register
within about **8 bit times**, the master samples a released SDA line and the
byte is corrupted — the first bit comes back as 1 (`0x5A` reads as `0xDA`), or
a byte in mid-transfer is damaged.

The budget therefore scales with the bit time:

| SCL | Bit time | Budget | Measured |
|-----|----------|--------|----------|
| 400 kHz | 2.5 us | ~20 us | 1 retry in 1 000 short reads without a guard |
| 100 kHz | 10 us | ~80 us | 0 retries in 1 000 short reads without a guard |

Every step between two `i2c_poll()` calls must stay under that budget.
`publish()` used to be the longest one; it is now split into 64-byte copy
chunks, 32-byte CRC steps and a single pointer swap, so the worst single step
is much shorter. The host recovers from any overflow by re-reading, and the map
CRC makes the corruption visible instead of silent, so this is a latency
trade-off, not data loss.

## Flags (`REG_FLAGS`)

| Bit | Mask | Set when |
|-----|------|----------|
| 0 | `0x01` | Search has completed |
| 1 | `0x02` | Search ended with an error |
| 2 | `0x04` | Manager busy (search/convert/read/EEPROM) |
| 3 | `0x08` | Register snapshot valid |
| 4 | `0x10` | Last DS2431 read OK |
| 5 | `0x20` | At least one temperature error this cycle |
| 6 | `0x40` | At least one DS18B20 is parasite-powered |
| 7 | `0x80` | Last `CMD=9` DS2431 block write succeeded |

## Invalid-slot markers

The bridge tracks the first 16 devices found by search; `REG_DEVICES` is
clamped to 16 so it matches the ROM table. Unused temperature slots read
`0x8000`/`0xFF` and unused ROM slots read all `0xFF` — a rescan that finds
fewer sensors does not leave stale data.
