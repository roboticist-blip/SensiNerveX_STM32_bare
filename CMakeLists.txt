# ============================================================
# SensiNerveX v2.0 – CMakeLists.txt
# Bare-metal STM32F405RGT6 build system
#
# Usage:
#   mkdir build && cd build
#   cmake .. -DCMAKE_TOOLCHAIN_FILE=../scripts/arm-none-eabi.cmake \
#            -DCMAKE_BUILD_TYPE=Release
#   make -j4
#
# Per-node build (set node ID):
#   cmake .. -DSNX_NODE_ID=0x02 ...
#
# Output: SensiNerveX.elf / .bin / .hex / .lst / .map
# ============================================================

cmake_minimum_required(VERSION 3.16)
project(SensiNerveX VERSION 2.0.0 LANGUAGES C ASM)

if(NOT DEFINED SNX_NODE_ID)
    set(SNX_NODE_ID "0x01")
endif()
message(STATUS "Building for Node ID: ${SNX_NODE_ID}")

set(CPU_FLAGS -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard)

set(C_FLAGS
    ${CPU_FLAGS}
    -std=c11
    -Wall -Wextra -Wno-unused-parameter
    -fdata-sections -ffunction-sections
    -fno-common -fno-exceptions
    -fstack-usage
    -DSNX_NODE_ID=${SNX_NODE_ID}
    -DSTM32F405xx
)

set(C_FLAGS_DEBUG   -O0 -g3 -DDEBUG)
set(C_FLAGS_RELEASE -O2 -g0 -DNDEBUG)

set(LINKER_SCRIPT "${CMAKE_SOURCE_DIR}/ld/STM32F405RGTx_FLASH.ld")

set(LINK_FLAGS
    ${CPU_FLAGS}
    -T${LINKER_SCRIPT}
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_BINARY_DIR}/SensiNerveX.map
    -Wl,--print-memory-usage
    -Wl,--cref
    -lm -lc -lgcc
)

set(SOURCES
    startup/startup_stm32f405.s
    src/main.c
    src/system_init.c
    src/features.c
    src/supervisor.c
    src/syscalls.c
    drivers/uart/uart_driver.c
    drivers/i2c/i2c_driver.c
    drivers/spi/spi_driver.c
    drivers/mpu6050/mpu6050_driver.c
    ml/mlp.c
    fs/sd_storage.c
    fs/fatfs/ff.c
    fs/fatfs/ffsystem.c
    fs/fatfs/ffunicode.c
    fed/federation.c
)

set(INCLUDES inc fs/fatfs)

add_executable(SensiNerveX.elf ${SOURCES})
target_include_directories(SensiNerveX.elf PRIVATE ${INCLUDES})

target_compile_options(SensiNerveX.elf PRIVATE
    $<$<COMPILE_LANGUAGE:C>:${C_FLAGS}>
    $<$<COMPILE_LANGUAGE:ASM>:${CPU_FLAGS} -x assembler-with-cpp>
    $<$<CONFIG:Debug>:${C_FLAGS_DEBUG}>
    $<$<CONFIG:Release>:${C_FLAGS_RELEASE}>
)

target_link_options(SensiNerveX.elf PRIVATE ${LINK_FLAGS})

find_program(OBJCOPY arm-none-eabi-objcopy REQUIRED)
find_program(OBJDUMP arm-none-eabi-objdump REQUIRED)
find_program(SIZE    arm-none-eabi-size    REQUIRED)

add_custom_command(TARGET SensiNerveX.elf POST_BUILD
    COMMAND ${OBJCOPY} -O binary   SensiNerveX.elf SensiNerveX.bin
    COMMAND ${OBJCOPY} -O ihex     SensiNerveX.elf SensiNerveX.hex
    COMMAND ${OBJDUMP} -d -S       SensiNerveX.elf > SensiNerveX.lst
    COMMAND ${SIZE} --format=berkeley SensiNerveX.elf
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Generating .bin .hex .lst"
)

find_program(OPENOCD openocd)
if(OPENOCD)
    add_custom_target(flash
        COMMAND ${OPENOCD}
            -f interface/stlink.cfg -f target/stm32f4x.cfg
            -c "program ${CMAKE_BINARY_DIR}/SensiNerveX.elf verify reset exit"
        DEPENDS SensiNerveX.elf COMMENT "Flashing via ST-Link + OpenOCD")
    add_custom_target(erase
        COMMAND ${OPENOCD}
            -f interface/stlink.cfg -f target/stm32f4x.cfg
            -c "init; reset halt; flash erase_sector 0 0 last; exit"
        COMMENT "Erasing flash")
endif()
