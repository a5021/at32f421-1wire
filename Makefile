# AT32F421 1-Wire-to-I2C sensor bridge (GCC, Make)

TARGET   := at32f421-1wire
BUILD    := build

CC       := arm-none-eabi-gcc
OBJCOPY  := arm-none-eabi-objcopy
SIZE     := arm-none-eabi-size

MCU      := -mcpu=cortex-m4 -mthumb -mfloat-abi=soft

INCLUDES := -Isrc -Iapp -Iprotocol -Ivendor/at32f421
DEFS     := -DAT32F421F8P7
DIAG_BUILD ?= 0
ifneq ($(DIAG_BUILD),0)
DEFS     += -DDIAG_BUILD
endif

# Maximum optimization for the target: -O3 enables the aggressive inlining,
# loop and IPA passes, and LTO must also be passed at link time together with
# -O3 so the link-time recompilation uses the same level. The remaining flags
# are size/ABI savings that no -O level enables implicitly.
OPT      := -O3 -flto -ffunction-sections -fdata-sections \
            -fomit-frame-pointer -fno-common -fno-ident \
            -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -fno-stack-protector -fmerge-constants

CFLAGS   := $(MCU) -std=gnu11 $(OPT) -g3 -Wall -Wextra -Wshadow \
            $(INCLUDES) $(DEFS) -MMD -MP

LDSCRIPT := vendor/at32f421/AT32F421x8_FLASH.ld
LDFLAGS  := $(MCU) $(OPT) -T$(LDSCRIPT) \
            --specs=nano.specs --specs=nosys.specs \
            -Wl,--gc-sections -Wl,--print-memory-usage \
            -Wl,-Map=$(BUILD)/$(TARGET).map

SRCS := \
	src/ow_hal.c \
	src/manager.c \
	src/rtc.c \
	src/event_log.c \
	src/onewire.c \
	src/ds18b20.c \
	src/ds2431.c \
	src/clock.c \
	app/aux_regs.c \
	app/i2c_hw.c \
	app/i2c_slave.c \
	app/rtc_hw.c \
	app/main.c \
	vendor/at32f421/system_at32f421.c

ASM_SRC := vendor/at32f421/startup_at32f421.s

OBJS := $(addprefix $(BUILD)/,$(notdir $(SRCS:.c=.o)))
OBJS += $(BUILD)/startup_at32f421.o

VPATH := src:app:vendor/at32f421

HOST_CC := gcc
PYTHON  ?= python
HOST_SRCS := \
	tests/run_tests.c \
	tests/test.c \
	tests/mock/ow_hal_mock.c \
	tests/mock/i2c_hw_mock.c \
	tests/mock/rtc_hw_mock.c \
	tests/test_rtc.c \
	tests/test_event_log.c \
	tests/test_i2c_slave.c \
	tests/test_crc.c \
	tests/test_timing.c \
	tests/test_encode.c \
	tests/test_bus.c \
	tests/test_search.c \
	tests/test_ds18b20.c \
	tests/test_ds2431.c \
	tests/test_state.c \
	tests/test_headers.c \
	app/aux_regs.c \
	app/i2c_slave.c \
	src/rtc.c \
	src/event_log.c \
	src/onewire.c \
	src/ds18b20.c \
	src/ds2431.c \
	src/manager.c \
	tests/test_aux_regs.c \
	tests/test_manager.c \
	tests/test_raw.c
HOST_CFLAGS := -std=c11 -O1 -g -Wall -Wextra -Wshadow -Wno-unused-parameter \
               -Isrc -Iapp -Iprotocol -Itests -Itests/mock -Itools/rp2040-tester/src
HOST_HDRS := $(wildcard tests/*.h tests/mock/*.h)
PROTOCOL_HDRS := $(wildcard protocol/*.h)
# The sanitizer runtimes are part of GCC on Linux and in CI; the MinGW build
# here has no libasan/libubsan, so these targets are Linux-only.
HOST_SAN_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer \
                  -fno-sanitize-recover=all
COV_DIR := build/cov
COV_CFLAGS := -std=c11 -O0 -g --coverage -Wall -Wextra -Wshadow \
              -Wno-unused-parameter -Isrc -Iapp -Iprotocol -Itests -Itests/mock \
              -Itools/rp2040-tester/src

# Flashing / debugging through CMSIS-DAP (WCH-Link) with pyOCD + Artery DFP.
PYOCD        ?= pyocd
PACK         ?= tools/packs/ArteryTek.AT32F421_DFP.2.2.0.pack
PYOCD_TARGET ?= -at32f421f8p7
PROBE        ?= BC723C76F8E8
PYOCD_CONN   := --pack $(PACK) -t=$(PYOCD_TARGET) -u $(PROBE)

OPENOCD      ?= tools/openocd-at32/openocd.exe
OPENOCD_SCRIPTS_DIR ?= tools/openocd-at32/scripts

.PHONY: all clean test test-asan test-bench fetch-docs coverage size flash flash-stlink erase \
        gdbserver debug demo

all: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).hex $(BUILD)/$(TARGET).bin

$(BUILD):
	@mkdir $(BUILD)

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/startup_at32f421.o: $(ASM_SRC) | $(BUILD)
	$(CC) $(MCU) -c -x assembler-with-cpp $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS) $(LDSCRIPT)
	$(CC) $(LDFLAGS) $(OBJS) -o $@

$(BUILD)/%.hex: $(BUILD)/%.elf
	$(OBJCOPY) -O ihex $< $@

$(BUILD)/%.bin: $(BUILD)/%.elf
	$(OBJCOPY) -O binary $< $@

size: $(BUILD)/$(TARGET).elf
	$(SIZE) $<

test: $(BUILD)/test_all $(BUILD)/test_ow_hal_hw $(BUILD)/test_decode
	$(BUILD)/test_all
	$(BUILD)/test_ow_hal_hw
	$(BUILD)/test_decode
	$(PYTHON) tools/check_regmap.py
	$(PYTHON) tools/protocol_manifest.py --check
	$(PYTHON) tools/vectors_to_c.py --check

# Windows-only: fake-port tests for the bench harness (no serial hardware).
test-bench:
	powershell -NoProfile -ExecutionPolicy Bypass -File tools/tests/bench.tests.ps1

# Download the Artery AT32F421 manuals into docs/datasheets/ (git-ignored).
fetch-docs:
	$(PYTHON) tools/fetch_docs.py

$(BUILD)/test_all: $(HOST_SRCS) $(HOST_HDRS) $(PROTOCOL_HDRS) | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -Werror $(HOST_SRCS) -o $@

$(BUILD)/test_decode: tests/test_decode.c protocol/at32f421_decode.h \
                      protocol/at32f421_vectors.h protocol/at32f421_regs.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -Werror tests/test_decode.c -o $@

test-asan: | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) $(HOST_SAN_FLAGS) $(HOST_SRCS) -o $(BUILD)/test_asan
	$(BUILD)/test_asan

coverage: | $(BUILD)
	@rm -rf $(COV_DIR)
	@mkdir -p $(COV_DIR)
	$(HOST_CC) $(COV_CFLAGS) $(HOST_SRCS) -o $(COV_DIR)/test_all_cov
	cd $(COV_DIR) && ./test_all_cov >/dev/null
	@gcov -o $(COV_DIR) $(COV_DIR)/test_all_cov-*.gcno \
	    | awk '/^File /{f=$$0; next} /^Lines executed/{if (f=="") next; sub("File ","",f); gsub(/[^A-Za-z0-9_.\/-]/,"",f); printf "%-28s %s %s\n", f, $$2, $$4; f=""}' \
	    | sort
	@rm -f *.gcov

$(BUILD)/test_ow_hal_hw: tests/test_ow_hal_hw.c src/ow_hal.c tests/test.c \
                         $(HOST_HDRS) tests/ow_hal_hw/at32f421.h | $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) -Wno-pointer-to-int-cast -Itests/ow_hal_hw $^ -o $@

flash: $(BUILD)/$(TARGET).elf
	$(PYOCD) flash $(PYOCD_CONN) -f 1M -e auto $<

flash-stlink: $(BUILD)/$(TARGET).elf
	OPENOCD_SCRIPTS=$(OPENOCD_SCRIPTS_DIR) $(OPENOCD) \
		-f interface/stlink.cfg -c "transport select hla_swd" \
		-f target/at32f421xx.cfg -c "adapter speed 1000" \
		-c "program $< verify reset exit"

demo:
	python tools/onewire_demo.py

erase:
	$(PYOCD) erase $(PYOCD_CONN) -e chip

gdbserver: $(BUILD)/$(TARGET).elf
	$(PYOCD) gdbserver $(PYOCD_CONN) -f 1M

debug: $(BUILD)/$(TARGET).elf
	arm-none-eabi-gdb $< -ex "target extended-remote :3333" -ex "monitor reset halt"

clean:
	@rm -rf $(BUILD)

-include $(wildcard $(BUILD)/*.d)
