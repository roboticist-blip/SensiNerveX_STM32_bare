# ============================================================
# arm-none-eabi.cmake – CMake cross-compilation toolchain
# for STM32 Cortex-M4 (SensiNerveX v2.0)
#
# Usage:
#   cmake .. -DCMAKE_TOOLCHAIN_FILE=../scripts/arm-none-eabi.cmake
# ============================================================

set(CMAKE_SYSTEM_NAME      Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

# ---- Toolchain prefix ----
# Adjust if toolchain is not on PATH
set(TOOLCHAIN_PREFIX "arm-none-eabi-")

find_program(CMAKE_C_COMPILER   ${TOOLCHAIN_PREFIX}gcc REQUIRED
             HINTS /usr/bin /usr/local/bin
                   /opt/arm-none-eabi/bin
                   "C:/Program Files (x86)/GNU Arm Embedded Toolchain/10 2021.10/bin"
                   "C:/Program Files/GNU Arm Embedded Toolchain/10 2021.10/bin")

find_program(CMAKE_ASM_COMPILER ${TOOLCHAIN_PREFIX}gcc REQUIRED)
find_program(CMAKE_OBJCOPY      ${TOOLCHAIN_PREFIX}objcopy REQUIRED)
find_program(CMAKE_OBJDUMP      ${TOOLCHAIN_PREFIX}objdump REQUIRED)
find_program(CMAKE_SIZE         ${TOOLCHAIN_PREFIX}size REQUIRED)

set(CMAKE_C_COMPILER_WORKS   1)
set(CMAKE_ASM_COMPILER_WORKS 1)

# ---- Target system (no OS) ----
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# ---- Default build type ----
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
    message(STATUS "No build type specified – defaulting to Release")
endif()
