# Runs a selection of the tests on FreeRTOS and lwIP in QEMU
cmake_minimum_required(VERSION 3.16)
project(cyclonedds_freertos LANGUAGES C)

get_filename_component(CDDS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../.. ABSOLUTE)
set(FREERTOS_DIR $ENV{FREERTOS_DIR})
set(LWIP_DIR $ENV{LWIP_DIR})
include(${LWIP_DIR}/src/Filelists.cmake)

set(WITH_FREERTOS ON CACHE BOOL "")
set(WITH_LWIP ON CACHE BOOL "")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "")
set(BUILD_IDLC OFF CACHE BOOL "")
set(ENABLE_ICEORYX OFF CACHE BOOL "")
set(ENABLE_SSL OFF CACHE BOOL "")
set(ENABLE_SECURITY OFF CACHE BOOL "")
# The tools cannot be built without an operating system
add_subdirectory(${CDDS_DIR} cyclonedds EXCLUDE_FROM_ALL)

add_library(freertos STATIC
  ${FREERTOS_DIR}/list.c
  ${FREERTOS_DIR}/queue.c
  ${FREERTOS_DIR}/tasks.c
  ${FREERTOS_DIR}/portable/GCC/ARM_CM7/r0p1/port.c
  ${FREERTOS_DIR}/portable/MemMang/heap_4.c
  ${LWIP_DIR}/contrib/ports/freertos/sys_arch.c
  ${lwipcore_SRCS}
  ${lwipcore4_SRCS}
  ${lwipcore6_SRCS}
  ${lwipapi_SRCS}
  ${LWIP_DIR}/src/netif/ethernet.c)

set(TESTS_DIR ${CMAKE_CURRENT_BINARY_DIR}/tests)
find_program(IDLC idlc REQUIRED)
foreach(idl RoundTrip Space)
  add_custom_command(
    OUTPUT ${TESTS_DIR}/${idl}.c ${TESTS_DIR}/${idl}.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${TESTS_DIR}
    COMMAND ${IDLC} -o ${TESTS_DIR} ${CDDS_DIR}/src/core/ddsc/tests/${idl}.idl
    DEPENDS ${CDDS_DIR}/src/core/ddsc/tests/${idl}.idl)
  list(APPEND idl_sources ${TESTS_DIR}/${idl}.c ${TESTS_DIR}/${idl}.h)
endforeach()

add_library(ucunit STATIC ${CDDS_DIR}/src/ucunit/src/ucunit.c)
add_library(CycloneDDS::ucunit ALIAS ucunit)
target_include_directories(ucunit PUBLIC ${CDDS_DIR}/src/ucunit/include ${TESTS_DIR}/include)
file(WRITE ${TESTS_DIR}/include/ucunit/export.h "#define UCUNIT_EXPORT\n")

# The headers for the theories are generated relative to PROJECT_SOURCE_DIR
include(${CDDS_DIR}/cmake/Modules/CUnit.cmake)
set(PROJECT_SOURCE_DIR ${CDDS_DIR})
add_cunit_executable(cunit_freertos
  ${CDDS_DIR}/src/ddsrt/tests/atomics.c
  ${CDDS_DIR}/src/ddsrt/tests/ifaddrs.c
  ${CDDS_DIR}/src/ddsrt/tests/retcode.c
  ${CDDS_DIR}/src/ddsrt/tests/select.c
  ${CDDS_DIR}/src/ddsrt/tests/string.c
  ${CDDS_DIR}/src/ddsrt/tests/sync.c
  ${CDDS_DIR}/src/ddsrt/tests/thread_cleanup.c
  ${CDDS_DIR}/src/core/ddsc/tests/basic.c
  ${CDDS_DIR}/src/core/ddsc/tests/register.c)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/cunit_freertos.c PROPERTIES COMPILE_DEFINITIONS main=test_main)
target_sources(cunit_freertos PRIVATE src/main.c ${idl_sources} ${CDDS_DIR}/src/core/ddsc/tests/test_util.c)
target_include_directories(cunit_freertos PRIVATE
  ${TESTS_DIR}
  ${CDDS_DIR}/src/core/ddsc/tests
  ${CDDS_DIR}/src/core/ddsc/src
  ${CDDS_DIR}/src/core/ddsi/src
  ${CDDS_DIR}/src/ddsrt/src)
target_link_libraries(cunit_freertos PRIVATE ddsc freertos)
target_link_options(cunit_freertos PRIVATE
  --crt0=semihost --oslib=semihost
  -Wl,--defsym=__ram=0x60000000,--defsym=__ram_size=0x01000000)
