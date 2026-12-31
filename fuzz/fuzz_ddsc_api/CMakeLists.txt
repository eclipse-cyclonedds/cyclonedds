#
# Copyright(c) 2026 ZettaScale Technology and others
#
# This program and the accompanying materials are made available under the
# terms of the Eclipse Public License v. 2.0 which is available at
# http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
# v. 1.0 which is available at
# http://www.eclipse.org/org/documents/edl-v10.php.
#
# SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause
#

project(fuzz_ddsc_api LANGUAGES C)
cmake_minimum_required(VERSION 3.16)

if(NOT TARGET CycloneDDS::ddsc)
  # Find the CycloneDDS package.
  find_package(CycloneDDS REQUIRED)
endif()

idlc_generate(
  TARGET "fuzz_ddsc_api_types"
  FILES "${CMAKE_CURRENT_SOURCE_DIR}/ddsc_api_types.idl"
  OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}"
  WARNINGS no-implicit-extensibility)

add_executable(fuzz_ddsc_api fuzz_ddsc_api.c)
target_include_directories(
  fuzz_ddsc_api PRIVATE
  "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(fuzz_ddsc_api "fuzz_ddsc_api_types" CycloneDDS::ddsc $ENV{LIB_FUZZING_ENGINE})
