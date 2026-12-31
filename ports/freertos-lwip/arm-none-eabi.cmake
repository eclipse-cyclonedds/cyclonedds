# Toolchain file to compile Cyclone DDS for FreeRTOS and lwIP on an ARM Cortex-M7, the sources
# are expected in the directories given by the environment variables FREERTOS_DIR and LWIP_DIR
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard")
# /usr/include/newlib: Debian and Ubuntu use the stdint.h of GCC instead of the one of newlib, then
# the 64-bit macros in inttypes.h are missing
foreach(dir
    /usr/include/newlib
    ${CMAKE_CURRENT_LIST_DIR}/include
    $ENV{FREERTOS_DIR}/include
    $ENV{FREERTOS_DIR}/portable/GCC/ARM_CM7/r0p1
    $ENV{LWIP_DIR}/src/include
    $ENV{LWIP_DIR}/contrib/ports/freertos/include)
  string(APPEND CMAKE_C_FLAGS_INIT " -isystem ${dir}")
endforeach()
