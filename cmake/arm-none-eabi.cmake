set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(TOOLCHAIN_PREFIX arm-none-eabi-)
set(CMAKE_C_COMPILER   ${TOOLCHAIN_PREFIX}gcc)
set(CMAKE_ASM_COMPILER ${TOOLCHAIN_PREFIX}gcc)
set(CMAKE_OBJCOPY      ${TOOLCHAIN_PREFIX}objcopy)
set(CMAKE_SIZE         ${TOOLCHAIN_PREFIX}size)

set(MCU_FLAGS "-mcpu=cortex-m4 -mthumb -mfloat-abi=soft")

# Keep in sync with OPT in the Makefile: -O3 with LTO passed at link time too.
set(OPT_FLAGS "-O3 -flto -ffunction-sections -fdata-sections \
    -fomit-frame-pointer -fno-common -fno-ident \
    -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -fno-stack-protector -fmerge-constants")

set(CMAKE_C_FLAGS_INIT   "${MCU_FLAGS} ${OPT_FLAGS}")
set(CMAKE_ASM_FLAGS_INIT "${MCU_FLAGS}")
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "${MCU_FLAGS} ${OPT_FLAGS} --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections")
