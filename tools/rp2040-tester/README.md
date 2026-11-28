# RP2040 I2C conformance tester for the AT32F421 1-Wire bridge

Autonomous tester for the bridge at `0x42`. It runs a fixed suite at boot,
prints one line per test over USB CDC and sets the Pico LED to the verdict.
No host software is required; the USB port is only the log.

## Wiring

| Pico | Bridge | Notes |
|------|--------|-------|
| GP4 | PA1 (SDA) | I2C0 SDA |
| GP5 | PA0 (SCL) | I2C0 SCL, also the PIO sampler input |
| GND | GND | common ground |
| 3V3 | - | 2.2 kOhm pull-up on SDA and SCL |

- Power the AT32 board as usual; do not back-power it from the Pico.
- **Disconnect the CH341A.** Its weak pull-ups and cable capacitance prevent
  a clean 400 kHz bus.
- 2.2 kOhm is the starting point. With long wires or high capacitance, drop
  to 1.5 kOhm; a 4.7 kOhm pull-up cannot meet the 300 ns fast-mode rise time.

## Build

Requires the Pico SDK 2.1.x and `arm-none-eabi-gcc`.

```sh
export PICO_SDK_PATH=/path/to/pico-sdk      # PowerShell: $env:PICO_SDK_PATH=...
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The PIO sampler is a single hand-encoded `in pins, 1` instruction, so the
build does not need the `pioasm` host tool.

Line editor host test:

```sh
make -C test test
```

Flash: hold BOOTSEL, plug the Pico in, copy `build/i2c_tester.uf2` to the
`RPI-RP2` drive.

## Running

On power-up the tester waits up to 3 s for the USB console, requests host UTC,
probes `0x42`, and runs the full suite. If no host answers `TIME?` with
`T<unix-seconds>`, it continues with the bridge's existing time or uptime.
`tools/bench.ps1` answers automatically from the Windows UTC clock. Commands:

```
run quick        T01-T34, about 40 s
run full         T01-T55, about 3 min
run soak N       full suite with the T36 soak extended to N seconds
results          print the last results again
abort            stop after the current test
info             tester version, SDK, clocks, pins, sampler rate
status           uptime, link speed, target, last run, snapshot summary
ping             probe 0x42 only
scan             probe every address 0x08..0x77
speed 100|400|auto   set the link; "400" requests 440 kHz and "100" requests 105.4 kHz, both calibrated to the measured SCL (400/100 kHz)
rescan           queue a 1-Wire ROM search
temp [n]         temperatures in C, all or one sensor
roms             ROM table with family and CRC-8
scratch [n]      select a sensor, wait a cycle, decode its scratchpad
eeprom           DS2431 bytes and status
dump [start] [len]   hex dump of the register map (default 0x00, 96 bytes)
reg <addr>       read one register
cmd <n>          write REG_CMD
select <n>       write REG_SELECTED
rtcset <unix>    set bridge UTC seconds
rtctest          short RTC advancement/tearing/reset-persistence test
log              show latest timestamped bridge events
probe <addr>     probe one I2C address
recover          nine clocks and STOP on the I2C bus
health [clear]   bus health: transactions, missed frames, sticky flags, verdict
fault <code>      arm one REG_FAULT code (1, 3, 4, 5)
fuzz [ops] [seed] inject faults on both sides with a reproducible seed
stress [n]       n map reads at the current link speed, with retry diagnostics
sample [bytes]   measure SCL with PIO (kHz, min/med/max, stretch)
bench            100 vs 400 kHz on a 64-byte read
watch temp|status|cycle   1 Hz display, any key stops
viz [hz]         JSON samples for tools/bridge-viz (1..10 Hz, q/ESC stops)
adc              RP2040 VSYS and chip temperature
clear            clear the terminal
history [clear]  show or reset the command history
bootsel          reboot the Pico into the UF2 bootloader
? or help        command list; help <cmd> for details
```

The prompt is `> `. The firmware echoes typed characters and supports
Backspace, Left/Right, Home/End (`ESC [ H/F` or `1~/4~`), Delete (`3~`),
Ctrl-A/E/K/U/W/L. Up/Down walk the history, which starts preloaded with
every command above and keeps exact duplicates out: typing an existing
command moves it to the newest position. `history clear` restores the
preloaded list.

While a suite is running only Ctrl-C is read: it prints
`[abort requested]` and stops after the current test. Arrow keys and other
characters do not abort.

## Live dashboard

`viz [hz]` (default 4 Hz, maximum 10 Hz) prints one JSON object per sample:

```
{"viz":1,"t":<ms>,"hz":4,"khz":400,"utc":<unix>,"rst":<status>,
 "map":"<512 hex chars>","log":"<512 hex chars>","lage":<ms>}
```

`map` is the raw 256-byte register file, `log` is the raw 256-byte journal
blob, `lage` is its age (the journal is re-read every 2 s). The tester does no
formatting: `tools/bridge-viz` decodes both blobs and verifies the CRC-16 and
per-record CRCs itself. While streaming, every byte except `q`, `Q`, ESC and
Ctrl-C is drained, so the dashboard stops the stream (`q`), sends the queued
command (`rescan`, `cmd`, `rtcset`, `select`) and restarts `viz` afterwards.
`{"viz":1,"bye":1}` is the last line before the prompt returns. See
`tools/bridge-viz/README.md` for the page.

LED:

| Pattern | Meaning |
|---------|---------|
| fast blink | suite running |
| solid | all tests passed |
| N blinks, pause | first failing suite: 1 bus, 2 map, 3 sensors, 4 stress |
| off | idle or no target |

## Tests

### Bus and transport (T01-T11)

| ID | Check |
|----|-------|
| T01 | ACK at `0x42` |
| T02 | NACK at `0x50-0x52`, `0x7F` |
| T03 | 16-byte header, magic, version |
| T04 | full 256-byte map, validation |
| T05 | register pointer auto-increment |
| T06 | pointer wraps `0xFE -> 0xFF -> 0x00` |
| T07 | repeated START read, then a normal transaction |
| T08 | pointer-to-read gap 0, 2, 5, 10, 20, 50 us |
| T09 | 400 kHz SCL: 390-410 kHz, duty sane |
| T10 | maximum SCL low (stretch) below 5 ms |
| T11 | 100 kHz vs 400 kHz duration ratio 3.0-5.0 |

SCL is sampled by PIO at 62.5 MHz (16 ns resolution) into a DMA buffer; the
shortest period gives the bus clock, the median gives the nominal duty and
the longest low gives the stretch.

### Register map (T12-T24)

| ID | Check |
|----|-------|
| T12 | magic `0x5A`, shared register-map version (currently `0x06`) |
| T13 | `REG_DS18B20` matches the `0x28` ROM count |
| T14 | Dallas CRC-8 for every stored ROM |
| T15 | unused slots: temp `0x8000`, status `0xFF`, ROM all `0xFF` |
| T16 | writes outside `0x0F`, `0x60`, `0x61` and unlocked `0x62` are ignored |
| T17 | `REG_SPEED` values other than 0/1 are ignored |
| T18 | unknown `REG_CMD` value changes nothing |
| T19 | speed 0/1 readback |
| T20 | command written while busy runs later, map intact |
| T21 | 400 reads during active cycles: no torn or invalid snapshot |
| T22 | cycle counter monotonic |
| T23 | BUSY flag sets and clears |
| T24 | header read ACKs while the manager is busy |

### Sensors (T25-T34)

| ID | Check |
|----|-------|
| T25 | every OK temperature is inside -55..125 C |
| T26 | five samples within 2 C |
| T27 | selected scratchpad CRC-8 |
| T28 | selections 0..3 expose the matching scratchpad |
| T29 | selection 15 publishes `0xFF` x 9 |
| T30 | DS2431 bytes and status stable across cycles |
| T31 | `CMD=2` rereads DS2431 with the same result |
| T32 | three rescans find the same ROM set |
| T33 | rescan queued while busy does not disturb the map |
| T34 | DS2413 is enumerated but not counted as DS18B20 |

### Stress (T35-T42)

| ID | Check |
|----|-------|
| T35 | 10 000 map reads, 0 errors, max latency recorded |
| T36 | soak (`g_soak_seconds`, default 60 s) |
| T37 | 4096 reads at random addresses and lengths |
| T38 | 1024 writes to read-only addresses leave the map intact |
| T39 | 1000 mixed read/write/command/NACK operations |
| T40 | 100 NACKs, then a valid map |
| T41 | 1000 alternating NACK/ACK transactions |
| T42 | final map valid and cycle still advancing |

### Health and recovery (T43-T47)

| ID | Check |
|----|-------|
| T43 | matched-address frame counter |
| T44 | health/counter clear |
| T45 | frame accounting under traffic |
| T46 | SDA-stuck policy, open-frame timeout, 1200 ms slow-master pause, active I2CEN abort |
| T47 | no false health flags under normal traffic |

### Fault injection (T48-T55)

| ID | Check |
|----|-------|
| T48 | corrupted address phases are detected by frame accounting |
| T49 | dropped/phantom frame injection |
| T50 | flipped payload byte fails map CRC |
| T51 | skipped byte is detected and the next read is clean |
| T52 | extra clock leaves the map intact |
| T53 | seeded random fuzz |
| T54 | fuzz replay has the same digest |
| T55 | corrupted command/speed/selection writes stay bounded |

`stress` and `soak` also print where the retries came from:

```
retry phase: busy 1, idle 0, unknown 0
retry offsets: 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 unknown 0
retry distortion: other 0 all-ff 0 ff-tail 0 header 0 seq 0 single-bit 1 byte-diff 0 unstable 0; last single-bit off 29 xor 0x04
  #1 validate try1 cycle 77 flags 0x1D off 29 single-bit xor 0x04 6 ms
```

`phase` says whether the manager was busy (converting, searching or
publishing) when the read failed, `manager` breaks that down by state,
`transport steps` says which of the three transactions failed, `bit positions`
shows which bit of the corrupted byte flipped, `offsets` is a 16-bucket
histogram over the 256-byte map, and `distortion` classifies all-FF, FF-tail,
header, sequence, single-bit, byte-diff and unstable rereads. Samples preserve
the exact offset, XOR mask, attempt, cycle, flags and duration.

`cmd 4` freezes the manager and `cmd 5` resumes it. A run with the manager
paused is the control experiment: a static map and no 1-Wire current at all.

The failure snapshot ends with `ouf <pos>@<ptr> frames <n> txn <n>`: the
transmit index and register pointer when the last underrun hit, then the
slave's matched-address counter next to the host's own transaction count. Equal
counters mean the address was matched and the fault is in the transmit path; a
gap means the address phase was lost.

### Bus health (T43-T47)

The slave reports matched addresses and sticky error flags; the tester
compares them with its own transaction count.

| ID | Check |
|----|-------|
| T43 | 16 register reads advance the slave frame counter by 32-34 |
| T44 | `CMD_CLEAR_COUNTERS` zeroes the frame counter and the flags |
| T45 | 500 reads: transaction count equals matched frames, nothing missed |
| T46 | SDA held low for 50 ms is detected as stuck, and the target answers after release |
| T47 | 200 normal reads raise no health flag |

### Fault injection (T48-T54)

The tester injects faults from both sides and checks that the diagnostics
see them.

| ID | Check |
|----|-------|
| T48 | 32 bit-banged address corruptions land as exactly 32 missed frames |
| T49 | 8 dropped + 8 phantom frame counts move the counter by exactly that |
| T50 | a flipped bit in the map is rejected by `REG_MAP_CRC` |
| T51 | a dropped byte shifts the stream and the next read is clean |
| T52 | one extra clock on the bus leaves the map intact |
| T53 | 400 seeded mixed operations, no invariant failure |
| T54 | the same seed replays the same digest |
| T55 | corrupted writes: unknown command and speed ignored, out-of-range selection bounded |

## Expected result on the 9-device bench

```
T01 ... T55 PASS
SUMMARY: 55/55 passed, 0 failed
RESULT: PASS
```

T09 should report about 400 kHz with a 1.5-1.9 us low phase; T35 about 10 000
good reads and a maximum single read near 6 ms.

Acceptance on the bench: `run soak 1800` gives about 270 000 map reads
(1.6 MB per minute) with 0 invalid and about 0.02 % retried reads, max
latency 6.5 ms, and `health` reports CLEAN afterwards.

## Manual checks

- Power the AT32 board off: the tester must finish the current test with a
  timeout, not hang, and the LED must show a failure.
- Power it back on and send `run quick`; no Pico reset is needed.
- A scope on SCL is optional: the PIO capture already reports the frequency.
