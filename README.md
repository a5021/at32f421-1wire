# AT32F421 1-Wire-to-I2C sensor bridge

AT32F421F8P7 (Cortex-M4, 64 KB flash, 16 KB SRAM, TSSOP20) firmware that
continuously polls DS18B20 temperature sensors and DS2431 EEPROMs over a
non-blocking, interrupt-free 1-Wire bus (TMR1 + DMA1) and exposes the latest
snapshot to any I2C master at address `0x42`. The repository also contains an
RP2040 conformance tester and a Web Serial dashboard for the bridge.

## Documentation

- [`docs/REFERENCES.md`](docs/REFERENCES.md) - AT32F421 datasheet and reference
  manual links. `make fetch-docs` puts them in the git-ignored
  `docs/datasheets/` directory.
- [`docs/STATUS.md`](docs/STATUS.md) - measured bench and acceptance state.
- [`docs/i2c-protocol.md`](docs/i2c-protocol.md) - I2C transaction rules,
  commands and the raw 1-Wire mailbox.
- [`protocol/README.md`](protocol/README.md) - shared version policy,
  protocol-change checklist and bench-sync rules.

## Hardware

| Signal | Pin | Notes |
|--------|-----|-------|
| 1-Wire bus | PA10 | TMR1_CH3, MUX 2, open-drain + 4.7k pull-up; 93 ohm series resistor at MCU |
| Strong pull-up | PA10 | push-pull output of the same pin (no MOSFET) |
| I2C2 SCL | PA0 | MUX 4, open-drain, external pull-up |
| I2C2 SDA | PA1 | MUX 4, open-drain, external pull-up |

The manager issues Read Power Supply (`0xB4`) with Skip ROM. If any DS18B20
reports parasite power, PA10 switches to push-pull during conversion; an
all-external bus keeps strong pull-up off. `REG_FLAGS` bit `0x40` publishes the
detected mode. **Current 93 ohm hardware:** the user measured 3.1 V at the
DS18B20 under load in `Convert T`. The earlier "below 3 V" claim was an
incorrect measurement and is withdrawn. A 22 ohm variant was tested and
rejected: a 1200 s soak at 400 kHz produced 509 retries in 182758 good reads
(2.79/1000), above the 1/1000 target, so the 93 ohm resistor was restored.
Power is sufficient at 3.1 V under load; no further power work is planned.

## Engine

* TMR1 runs at 1 MHz. SCLK is 120 MHz from the 8 MHz HEXT (PLL ×15), or
  HICK/2 (4 MHz, PLL ×30) on a crystal-less board. `clock_config()` decodes
  the tree back from CRM and publishes it, so the timer divisor
  (`APB2/1 MHz - 1`) and the I2C prescalers follow the clock that is really
  running instead of a hardcoded 120 MHz.
* I2C2 clocking is computed from APB1: `APB1/(2·SCL)` in standard mode,
  `APB1/(3·SCL)` for 400 kHz fast mode with the 1:2 high:low ratio.
* CH3 = output (PWM mode B), CH2 compare feeds the next low phase through
  DMA1 channel 3.
* CH4 captures the counter at each rising edge into DMA1 channel 4.
* One-cycle mode: a pass stops itself at its update event. CH3's compare is
  preloaded with 0 for that event, so the line is released HIGH by hardware
  (multi-slot writes get that 0 from the DMA feed instead).
* No interrupts: every `_start` arms one hardware pass, `_poll` waits for the
  timer update flag.

Timings live in `src/ow_config.h` (`OW_T_LOW1/LOW0/GUARD`, reset 480/960 µs,
sample threshold `OW_T_SAMPLE_MAX`, capture filter `OW_C4DF`).

## API

All sensor functions are split into `_start` (arms the operation, returns
immediately) and `_poll` (advances the state machine). Buffers passed to
`_start` must stay valid until the matching `_poll` leaves `OW_BUSY`.

```c
#include "clock.h"
#include "ow_hal.h"
#include "ds18b20.h"

static ds18b20_t sensor;

clock_config();
ow_hal_init();
ds18b20_init(&sensor, true);       /* parasite power */
ds18b20_temp_start(&sensor, 0);    /* 0 = Skip ROM */

for (;;) {
    int16_t raw;
    if (ds18b20_temp_poll(&sensor, &raw) != OW_BUSY) {
        /* raw / 16 = °C, restart */
        ds18b20_temp_start(&sensor, 0);
    }
}
```

`onewire.h` exposes reset/write/read primitives and the ROM search state
machine. `ds2431.h` supports Read Memory (no CRC) and block-aligned 8-byte
writes (`Write Scratchpad` → verify echo/PF/CRC-16 → `Copy Scratchpad` →
status `0xAA`, `tPROG` = 11 ms).

## Host bridge (I2C2 + CH341A)

The board exposes the sensor snapshot as an I2C slave at address `0x42`.
I2C2 is polled (no interrupts, clock stretching enabled); the 1-Wire manager
runs in the same superloop and never blocks.

Full register map: `docs/register-map.md` (addresses, flags, writable
registers, invalid-slot markers). Short summary:

| Address | Name | Meaning |
|---------|------|---------|
| `0x00` | `REG_MAGIC` | `0x5A` sanity byte |
| `0x01` | `REG_VERSION` | Register-map version `0x08` |
| `0x00` (bank 3) | `REG_INFO_*` | Identity, firmware version and capability page |
| `0x02` | `REG_FLAGS` | Search/busy/snapshot/error/parasite-power flags |
| `0x03` | `REG_DEVICES` | Devices found by search, clamped to 16 |
| `0x04` | `REG_DS18B20` | DS18B20 count (may exceed 16) |
| `0x05` | `REG_ERROR` | Last error code |
| `0x06` | `REG_CYCLE` | Cycle counter, little-endian |
| `0x0F` | `REG_SPEED` | `0` = 100 kHz, `1` = 400 kHz (writable) |
| `0x10..0x2F` | `REG_TEMP` | 16 × `int16` raw temp (1/16 °C), `0x8000` invalid |
| `0x30..0x3F` | `REG_TEMP_STATUS` | Per-sensor status, `0xFF` invalid |
| `0x40..0x47` | `REG_EEPROM` | Last DS2431 read block |
| `0x48` | `REG_EEPROM_STATUS` | DS2431 status (`0x00` OK, `0xFF` invalid) |
| `0x53..0x56` | `REG_RTC_UNIX` | Unix seconds set over I2C |
| `0x57` | `REG_RTC_STATUS` | RTC valid/source/stale flags |
| `0x58..0x5B` | `REG_LOG_*` | Paged 12-event journal with timestamps |
| `0x60` | `REG_CMD` | Command: `1` rescan, `2` reread DS2431, `3` clear counters, `4` pause, `5` resume, `6` software reset, `7` clear stall counters, `8` clear event log, `9` DS2431 block write, `10` DS2413 PIO read, `11` DS2413 PIO write |
| `0x61` | `REG_SELECTED` | Sensor whose scratchpad is exposed (low nibble, writable) |
| `0x70..0x78` | `REG_SCRATCH` | Selected DS18B20 scratchpad (9 bytes) |
| `0x80..0xFF` | `REG_ROMS` | 16 × 8-byte ROM table |

The bridge tracks the first 16 devices a search finds; unused temperature
slots read `0x8000`/`0xFF` and unused ROM slots read all `0xFF`.

Register-map version `0x08` adds a raw 1-Wire mailbox selected by
`REG_BANK` (`0x4B`): with `REG_BANK=1`, `0x40..0x7F` exposes reset / write /
read / strong-pull-up / search transactions. This is what the Linux
`at32f421_w1` master uses. See `docs/register-map.md` and
`docs/i2c-protocol.md` for the mailbox layout.

Run the demo:

```sh
python tools/onewire_demo.py
python tools/onewire_demo.py --loop 3 --scratch --raw
python tools/onewire_demo.py --rescan --speed 400
```

The CH341A bridge itself generates about 100 kHz; `--speed 400` changes the
slave timing, but a 400 kHz master is needed to verify 400 kHz on the wire.
The Pico tester requests 440 kHz to compensate for the DW_apb_i2c overhead
and measures 400 kHz on SCL.

Only `REG_SPEED`, `REG_RTC_UNIX`, `REG_LOG_OFFSET`, `REG_CMD`, `REG_SELECTED`,
`REG_BANK` and unlocked `REG_FAULT` are writable; writes to any other register
are ignored. With `REG_BANK=1`, writes to `0x40..0x7F` target the raw mailbox
instead. STOP-latched commands, selections and RTC writes are dispatched at the
next idle main-loop point. `REG_FAULT` requires key `0xA5` followed by a code
within 10 ms.

The ERTC clock uses `HEXT/32` and survives WDT/software reset. The Pico tester
requests the host time at startup (`TIME?`), then sets the bridge before
running its boot suite. The 12-event journal survives WDT/software reset in
`.noinit`; its format and Linux read procedure are in `docs/event-log.md`.

### Conformance tester (RP2040)

`tools/rp2040-tester/` is an autonomous Pico tester for this bridge: the
T01–T55 suite (58 checks), 400 kHz measured with a PIO sampler, stress and
fuzzing, the verdict on the LED, a plain-text console over USB CDC and the
`viz` JSON stream for the dashboard. See its README for wiring, build and
the full test list. It also documents the 2.2 kOhm pull-up requirement
and the need to disconnect the CH341A.

## Build

Requires `arm-none-eabi-gcc` (newlib) and GNU make.

```sh
make            # build/at32f421-1wire.elf + .hex + .bin
make test       # host tests, decoder + protocol checks (1061 + 206 + 76 checks)
make test-asan  # host tests under ASan/UBSan (Linux/CI)
make coverage   # gcov line coverage per file
make DIAG_BUILD=1   # diagnostics: no I2C recovery, hardware WDT or manager watchdog
make size
```

Firmware targets build at `-O3` with link-time optimization: `-flto` is passed
at both compile and link time, with the same `-O3` level at link so the LTO
recompilation matches. Section GC, frame-pointer omission, no unwind tables,
no stack protector and constant merging are enabled as well. The flag set is
`OPT` in the Makefile and `OPT_FLAGS` in `cmake/arm-none-eabi.cmake`; keep them
in sync. Host tests stay at `-O1` and the coverage build at `-O0`.

CMake (same toolchain flags, `cmake/arm-none-eabi.cmake`):

```sh
cmake -S . -B build -G "MinGW Makefiles" \
      -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
cmake --build build
# Diagnostic variant:
cmake -S . -B build-diag -G "MinGW Makefiles" \
      -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake -DDIAG_BUILD=ON
cmake --build build-diag
```

## Flashing and debugging

The board can be wired to either the WCH-Link CMSIS-DAP probe or an ST-Link.
pyOCD talks to the WCH-Link through libusb; the AT32F421F8P7 target and its 64K
flash algorithm come from the Artery DFP pack stored in `tools/packs/`.

Tooling:

* `pyocd` (Python 3.14 user install) + `pyusb` + `libusb-package`
* `tools/packs/ArteryTek.AT32F421_DFP.2.2.0.pack` (included)
* Artery OpenOCD for ST-Link (`make flash-stlink`) is **not** included: it is
  an 8.6 MB GPL binary. Download
  `tool-openocd-at32-0.1100.220911.tar.gz` from
  <https://github.com/ArteryTek/openocd/releases/tag/v1.0.0> and unpack
  `bin-windows_amd64/openocd.exe` plus `scripts/` into `tools/openocd-at32/`.
  Its CMSIS-DAP backend is HID-only and cannot see the WCH-Link v2 interface.

```sh
make flash       # erase/program/verify build/at32f421-1wire.elf
make flash-stlink # same, through Artery OpenOCD + ST-Link
make erase       # full chip erase
make gdbserver   # pyOCD GDB server on :3333
make debug       # arm-none-eabi-gdb + reset halt
```

Probe serial and target are Make variables:

```sh
make flash PROBE=<serial> PYOCD_TARGET=-at32f421f8p7
```

The leading dash in `-at32f421f8p7` comes from the vendor PDSC device name;
keep it. Verified on hardware: SWD at 1 MHz, flash program/verify, reset, and
GDB attach all work. The 8 MHz HEXT crystal is present on the current board
(the clock path selects HEXT and reports 120 MHz).

## Prior art

The non-blocking 1-Wire device management here follows the ideas of
[`a5021/stm32-async-1wire`](https://github.com/a5021/stm32-async-1wire):
a timer/DMA bit-slot engine, state-machine device drivers, and no blocking
delays in the manager. This repository does not include or link that library;
the AT32F421 implementation is independent.

## License

Project code is MIT licensed; see `LICENSE`. Vendor CMSIS headers, startup
files, linker scripts and the Artery DFP pack keep their own licenses.
