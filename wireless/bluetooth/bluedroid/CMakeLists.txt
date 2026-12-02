# ##############################################################################
# apps/wireless/bluetooth/bluedroid/CMakeLists.txt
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

if(CONFIG_BLUEDROID)

  # The ESP-IDF sources, fetched and patched as the Makefile does: a shallow,
  # sparse, blob-less clone of one commit.

  set(BLUEDROID_DIR ${CMAKE_CURRENT_LIST_DIR}/esp-idf)
  set(BLUEDROID_URL https://github.com/espressif/esp-idf.git)

  if(NOT EXISTS ${BLUEDROID_DIR})
    set(BLUEDROID_TMP ${BLUEDROID_DIR}.tmp)
    file(GLOB BLUEDROID_PATCHES ${CMAKE_CURRENT_LIST_DIR}/patches/*.patch)
    list(SORT BLUEDROID_PATCHES)
    file(REMOVE_RECURSE ${BLUEDROID_TMP})

    message(STATUS "Downloading: ESP-IDF ${CONFIG_BLUEDROID_VERSION} "
                   "(components/bt)")

    set(BLUEDROID_STEPS
        "git init -q ${BLUEDROID_TMP}"
        "git -C ${BLUEDROID_TMP} sparse-checkout set --cone \
components/bt/host/bluedroid components/bt/common \
components/bt/ble_profiles/common"
        "git -C ${BLUEDROID_TMP} fetch -q --depth 1 --filter=blob:none \
${BLUEDROID_URL} ${CONFIG_BLUEDROID_VERSION}"
        "git -C ${BLUEDROID_TMP} checkout -q FETCH_HEAD")
    foreach(patch ${BLUEDROID_PATCHES})
      list(APPEND BLUEDROID_STEPS
           "patch -s -N -p1 -d ${BLUEDROID_TMP} -i ${patch}")
    endforeach()

    foreach(step ${BLUEDROID_STEPS})
      separate_arguments(step_cmd UNIX_COMMAND "${step}")
      execute_process(COMMAND ${step_cmd} RESULT_VARIABLE result)
      if(NOT result EQUAL 0)
        message(FATAL_ERROR "Bluedroid download failed: ${step}")
      endif()
    endforeach()

    file(RENAME ${BLUEDROID_TMP} ${BLUEDROID_DIR})
  endif()

  set(BT ${BLUEDROID_DIR}/components/bt)
  set(HOST ${BT}/host/bluedroid)
  set(COMMON ${BT}/common)

  # The sources ESP-IDF builds for Bluedroid, less those the Makefile leaves out
  # (see there why).

  set(HOST_DIRS
      api
      bta/ar
      bta/av
      bta/dm
      bta/gatt
      bta/hd
      bta/hf_ag
      bta/hf_client
      bta/hh
      bta/jv
      bta/pba
      bta/sdp
      bta/sys
      btc/core
      btc/profile/std/a2dp
      btc/profile/std/avrc
      btc/profile/std/gap
      btc/profile/std/gatt
      btc/profile/std/hf_ag
      btc/profile/std/hf_client
      btc/profile/std/hid
      btc/profile/std/l2cap
      btc/profile/std/pba
      btc/profile/std/sdp
      btc/profile/std/spp
      config
      device
      hci
      main
      stack/a2dp
      stack/avct
      stack/avdt
      stack/avrc
      stack/btm
      stack/btu
      stack/gap
      stack/gatt
      stack/goep
      stack/hcic
      stack/hid
      stack/l2cap
      stack/obex
      stack/rfcomm
      stack/sdp
      stack/smp)

  set(HOST_SKIP
      api/esp_ble_cte_api.c
      api/esp_ble_iso_api.c
      api/esp_ble_l2cap_api.c
      hci/ble_hci_iso.c
      stack/btm/btm_ble_cte.c
      stack/btm/btm_ble_iso.c
      stack/btm/btm_ble_pseudo.c
      stack/gatt/gatt_eatt.c
      stack/l2cap/l2c_ble_ecfc.c
      stack/l2cap/l2c_ble_le_coc.c
      btc/profile/std/l2cap/btc_l2cap.c
      btc/profile/std/spp/btc_spp.c)

  set(BLUEDROID_SRCS)
  foreach(dir ${HOST_DIRS})
    file(GLOB srcs ${HOST}/${dir}/*.c)
    list(APPEND BLUEDROID_SRCS ${srcs})
  endforeach()

  foreach(skip ${HOST_SKIP})
    list(REMOVE_ITEM BLUEDROID_SRCS ${HOST}/${skip})
  endforeach()

  file(GLOB srcs ${COMMON}/btc/core/*.c ${COMMON}/osi/*.c)
  list(APPEND BLUEDROID_SRCS ${srcs} ${COMMON}/hci_log/bt_hci_log.c)

  set(BLUEDROID_SBC)
  if(CONFIG_BLUEDROID_A2DP)
    file(GLOB BLUEDROID_SBC ${HOST}/external/sbc/decoder/srce/*.c
         ${HOST}/external/sbc/encoder/srce/*.c ${HOST}/external/sbc/plc/*.c)
    list(APPEND BLUEDROID_SRCS ${BLUEDROID_SBC})
  endif()

  # Include directories: the port's first, then the stack's own

  # The public ones (include/ and the stack's API), then the private ones

  set(BLUEDROID_API_INCDIRS ${CMAKE_CURRENT_LIST_DIR}/include
                            ${HOST}/api/include/api)
  set(BLUEDROID_INCDIRS ${CMAKE_CURRENT_LIST_DIR}/port/include)

  foreach(
    dir
    bta/include
    bta/ar/include
    bta/av/include
    bta/dm/include
    bta/gatt/include
    bta/hf_ag/include
    bta/hf_client/include
    bta/hd/include
    bta/hh/include
    bta/jv/include
    bta/pba/include
    bta/sdp/include
    bta/sys/include
    device/include
    hci/include
    btc/profile/esp/include
    btc/profile/std/a2dp/include
    btc/profile/std/include
    btc/include
    stack/btm/include
    stack/gap/include
    stack/gatt/include
    stack/hid/include
    stack/l2cap/include
    stack/sdp/include
    stack/smp/include
    stack/avct/include
    stack/avrc/include
    stack/avdt/include
    stack/a2dp/include
    stack/rfcomm/include
    stack/obex/include
    stack/goep/include
    stack/include
    common/include
    config/include)
    list(APPEND BLUEDROID_INCDIRS ${HOST}/${dir})
  endforeach()

  foreach(
    dir
    osi/include
    api/include/api
    btc/profile/esp/include
    btc/profile/esp/blufi/include
    hci_log/include
    osal/include
    btc/include
    include)
    list(APPEND BLUEDROID_INCDIRS ${COMMON}/${dir})
  endforeach()

  list(APPEND BLUEDROID_INCDIRS ${BT}/ble_profiles/common/include)

  if(CONFIG_BLUEDROID_A2DP)
    list(APPEND BLUEDROID_INCDIRS ${HOST}/external/sbc/decoder/include
         ${HOST}/external/sbc/encoder/include ${HOST}/external/sbc/plc/include)
  endif()

  if(CONFIG_BLUEDROID_SMP)
    list(APPEND BLUEDROID_INCDIRS
         ${NUTTX_APPS_DIR}/crypto/tinycrypt/tinycrypt/lib/include)
  endif()

  # The stack's own files are built as ESP-IDF builds them (see the Makefile)

  set(BLUEDROID_CFLAGS
      -Wno-format
      -Wno-implicit-fallthrough
      -Wno-unused-const-variable
      -Wno-address-of-packed-member
      -Wno-undef
      -Wno-shadow
      -Wno-strict-prototypes
      -Wno-unused-but-set-variable
      "-DUNUSED(x)=(void)(x)"
      -Wno-pointer-to-int-cast
      -Desp_system_get_time=bluedroid_timer_get_time
      -include${CMAKE_CURRENT_LIST_DIR}/port/include/bluedroid_osi.h)

  if(CONFIG_ARCH_TOOLCHAIN_CLANG)
    list(APPEND BLUEDROID_CFLAGS -Wno-gnu-variable-sized-type-not-at-end
         -Wno-enum-conversion -Wno-constant-logical-operand
         -Wno-unused-function)
  endif()

  set_source_files_properties(${BLUEDROID_SRCS}
                              PROPERTIES COMPILE_OPTIONS "${BLUEDROID_CFLAGS}")

  # The SBC codec's fixed-point arithmetic lets signed sums wrap around.

  if(BLUEDROID_SBC)
    set_source_files_properties(
      ${BLUEDROID_SBC} PROPERTIES COMPILE_OPTIONS "${BLUEDROID_CFLAGS};-fwrapv")
  endif()

  nuttx_add_library(bluedroid)
  target_sources(
    bluedroid
    PRIVATE ${BLUEDROID_SRCS} port/bluedroid_freertos.c port/bluedroid_timer.c
            port/bluedroid_nvs.c port/bluedroid_log.c port/bluedroid_hci.c)
  target_include_directories(bluedroid PUBLIC ${BLUEDROID_API_INCDIRS})
  target_include_directories(bluedroid PRIVATE ${BLUEDROID_INCDIRS})

  if(CONFIG_BLUEDROID_DEMO)
    nuttx_add_application(
      NAME
      bluedroid
      PRIORITY
      ${CONFIG_BLUEDROID_DEMO_PRIORITY}
      STACKSIZE
      ${CONFIG_BLUEDROID_DEMO_STACKSIZE}
      MODULE
      ${CONFIG_BLUEDROID_DEMO}
      INCLUDE_DIRECTORIES
      $<GENEX_EVAL:$<TARGET_PROPERTY:bluedroid,INTERFACE_INCLUDE_DIRECTORIES>>
      SRCS
      bluedroid_main.c
      DEPENDS
      bluedroid)
  endif()

endif()
