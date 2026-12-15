# ##############################################################################
# apps/netutils/nanopb/CMakeLists.txt
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more contributor
# license agreements.  See the NOTICE file distributed with this work for
# additional information regarding copyright ownership.  The ASF licenses this
# file to you under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License.  You may obtain a copy of
# the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations under
# the License.
#
# ##############################################################################

if(CONFIG_NETUTILS_NANOPB)

  set(NANOPB_DIR ${CMAKE_CURRENT_LIST_DIR}/nanopb)
  set(NANOPB_VERSION ${CONFIG_NETUTILS_NANOPB_VERSION})

  set(NANOPB_URL
      https://github.com/nanopb/nanopb/releases/download/nanopb-${NANOPB_VERSION}
  )

  # The example needs the generator, that is only in the packages of each host.
  # The library only needs the sources.

  if(NOT CONFIG_NETUTILS_NANOPB_EXAMPLE)
    set(NANOPB_PACKAGE nanopb-${NANOPB_VERSION}.tar.gz)
  elseif(CONFIG_HOST_WINDOWS)
    set(NANOPB_PACKAGE nanopb-${NANOPB_VERSION}-windows-x86.zip)
  elseif(CONFIG_HOST_LINUX)
    set(NANOPB_PACKAGE nanopb-${NANOPB_VERSION}-linux-x86.tar.gz)
  else()
    set(NANOPB_PACKAGE
        nanopb-${NANOPB_VERSION}-macosx-${CMAKE_HOST_SYSTEM_PROCESSOR}.tar.gz)
  endif()

  if(NOT EXISTS ${NANOPB_DIR})
    FetchContent_Declare(
      nanopb
      URL ${NANOPB_URL}/${NANOPB_PACKAGE} SOURCE_DIR ${NANOPB_DIR} BINARY_DIR
          ${CMAKE_BINARY_DIR}/apps/netutils/nanopb/nanopb
      DOWNLOAD_NO_PROGRESS true
      TIMEOUT 60)

    FetchContent_GetProperties(nanopb)

    if(NOT nanopb_POPULATED)
      FetchContent_Populate(nanopb)
    endif()
  endif()

  nuttx_add_library(nanopb STATIC)
  target_sources(
    nanopb PRIVATE ${NANOPB_DIR}/pb_common.c ${NANOPB_DIR}/pb_decode.c
                   ${NANOPB_DIR}/pb_encode.c)
  target_include_directories(nanopb PUBLIC ${NANOPB_DIR})

  if(CONFIG_NETUTILS_NANOPB_MALLOC)
    target_compile_definitions(nanopb PRIVATE PB_ENABLE_MALLOC)
  endif()

  set_property(
    TARGET nuttx
    APPEND
    PROPERTY NUTTX_INCLUDE_DIRECTORIES ${NANOPB_DIR})

  if(CONFIG_NETUTILS_NANOPB_EXAMPLE)
    set(EXAMPLE_DIR ${NANOPB_DIR}/examples/simple)

    add_custom_command(
      OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/simple.pb.c
             ${CMAKE_CURRENT_BINARY_DIR}/simple.pb.h
      COMMAND
        ${NANOPB_DIR}/generator-bin/nanopb_generator
        --output-dir=${CMAKE_CURRENT_BINARY_DIR} --options-path=${EXAMPLE_DIR}
        --proto-path=${EXAMPLE_DIR} ${EXAMPLE_DIR}/simple.proto
      DEPENDS ${EXAMPLE_DIR}/simple.proto)

    nuttx_add_application(
      NAME
      nanopb_example
      PRIORITY
      ${CONFIG_NETUTILS_NANOPB_EXAMPLE_PRIORITY}
      STACKSIZE
      ${CONFIG_NETUTILS_NANOPB_EXAMPLE_STACKSIZE}
      MODULE
      ${CONFIG_NETUTILS_NANOPB_EXAMPLE}
      SRCS
      ${EXAMPLE_DIR}/simple.c
      ${CMAKE_CURRENT_BINARY_DIR}/simple.pb.c
      INCLUDE_DIRECTORIES
      ${NANOPB_DIR}
      ${CMAKE_CURRENT_BINARY_DIR}
      DEPENDS
      nanopb)
  endif()

endif()
