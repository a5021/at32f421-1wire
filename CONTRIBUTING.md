# Contributing

## Build

### Firmware (ARM GCC)

```sh
make all               # build ELF, HEX, BIN
make size              # print flash/RAM usage
make clean             # remove build/
```

Requires `arm-none-eabi-gcc` on `PATH`.

### Host tests

```sh
make test              # build and run build/test_all, build/test_ow_hal_hw,
                       # and tools/check_regmap.py
make test-asan         # same suite under ASan + UBSan (Linux/CI only)
make coverage          # gcov line coverage per file
```

Host tests run on the host GCC and cover the protocol layer (`onewire.c`,
`ds18b20.c`, `ds2431.c`, `ow_crc.c`), the manager state machine
(`src/manager.c`), the event journal (`src/event_log.c`), the RTC
(`src/rtc.c`) and the I2C bridge logic (`app/i2c_slave.c`,
`app/aux_regs.c`) through `tests/mock/`. They do **not** cover the register
level HAL (`src/ow_hal.c` on target, `app/i2c_hw.c`, `src/clock.c`) or
`app/main.c`; those need the hardware checks.

The web dashboard has its own unit tests:

```sh
cd tools/bridge-viz && npm test
```

### Continuous integration

`.github/workflows/ci.yml` runs the host tests, the sanitizer build, the
dashboard tests, and firmware builds with both Make and CMake (production and
`DIAG_BUILD`) on every push and pull request. The firmware job restores the
pinned Arm GNU toolchain from the Actions cache and downloads it only when the
cache is cold.

## Flashing

```sh
make flash-stlink      # via OpenOCD + ST-Link
make flash             # via pyOCD + CH341/WCH-Link
```

## Adding a register

Register constants live in `src/manager.h` and are duplicated in
`tools/onewire_demo.py`, `tools/bridge-viz/js/regmap.js` and documented in
`docs/register-map.md`. Keep all of them in sync; `make test` runs
`tools/check_regmap.py`, which compares both host copies against the header.

## Running on hardware

1. Connect PA10 to the 1-Wire bus (with 4.7 kΩ pull-up).
2. Connect PA0/PA1 to I2C2 (with external pull-ups).
3. Flash the firmware.
4. Run `python tools/onewire_demo.py` to read the bridge over CH341A I2C.
