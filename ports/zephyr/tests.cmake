# Builds a selection of the tests into the application
set(CDDS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(TESTS_DIR ${CMAKE_CURRENT_BINARY_DIR}/tests)

find_program(IDLC idlc REQUIRED)
foreach(idl RoundTrip Space)
  add_custom_command(
    OUTPUT ${TESTS_DIR}/${idl}.c ${TESTS_DIR}/${idl}.h
    COMMAND ${CMAKE_COMMAND} -E make_directory ${TESTS_DIR}
    COMMAND ${IDLC} -o ${TESTS_DIR} ${CDDS_DIR}/src/core/ddsc/tests/${idl}.idl
    DEPENDS ${CDDS_DIR}/src/core/ddsc/tests/${idl}.idl)
  target_sources(app PRIVATE ${TESTS_DIR}/${idl}.c ${TESTS_DIR}/${idl}.h)
endforeach()

add_library(ucunit INTERFACE)
add_library(CycloneDDS::ucunit ALIAS ucunit)
target_sources(ucunit INTERFACE ${CDDS_DIR}/src/ucunit/src/ucunit.c)
target_include_directories(ucunit INTERFACE ${CDDS_DIR}/src/ucunit/include ${TESTS_DIR}/include)
file(WRITE ${TESTS_DIR}/include/ucunit/export.h "#define UCUNIT_EXPORT\n")

# The executable is not built, it is only used to get the generated main and the sources for the
# application. The headers for the theories are generated relative to PROJECT_SOURCE_DIR.
include(${CDDS_DIR}/cmake/Modules/CUnit.cmake)
set(app_source_dir ${PROJECT_SOURCE_DIR})
get_filename_component(PROJECT_SOURCE_DIR ${CDDS_DIR} ABSOLUTE)
add_cunit_executable(cunit_zephyr
  ${CDDS_DIR}/src/ddsrt/tests/atomics.c
  ${CDDS_DIR}/src/ddsrt/tests/ifaddrs.c
  ${CDDS_DIR}/src/ddsrt/tests/retcode.c
  ${CDDS_DIR}/src/ddsrt/tests/select.c
  ${CDDS_DIR}/src/ddsrt/tests/string.c
  ${CDDS_DIR}/src/ddsrt/tests/sync.c
  ${CDDS_DIR}/src/ddsrt/tests/thread_cleanup.c
  ${CDDS_DIR}/src/core/ddsc/tests/basic.c
  ${CDDS_DIR}/src/core/ddsc/tests/register.c)
set(PROJECT_SOURCE_DIR ${app_source_dir})
set_target_properties(cunit_zephyr PROPERTIES EXCLUDE_FROM_ALL 1)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/cunit_zephyr.c PROPERTIES COMPILE_DEFINITIONS main=cunit_main)
get_target_property(tests_sources cunit_zephyr SOURCES)

GENERATE_CDDS_CONF("config.xml" "${TESTS_DIR}/tests_config.h")
target_sources(app PRIVATE src/tests_main.c ${tests_sources} ${CDDS_DIR}/src/core/ddsc/tests/test_util.c)
target_link_libraries(app PRIVATE CycloneDDS::ucunit)
target_compile_definitions(app PRIVATE _POSIX_C_SOURCE=200809L)
target_include_directories(app PRIVATE
  ${TESTS_DIR}
  ${CDDS_DIR}/src/core/ddsc/tests
  ${CDDS_DIR}/src/core/ddsc/src
  ${CDDS_DIR}/src/core/ddsi/src
  ${CDDS_DIR}/src/ddsrt/src)
