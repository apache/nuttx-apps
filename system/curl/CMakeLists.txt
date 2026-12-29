# ##############################################################################
# apps/system/curl/CMakeLists.txt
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

if(CONFIG_SYSTEM_CURL)
  set(SRCS curl_main.c)
  set(DEPS)
  set(INCDIR)
  if(CONFIG_SYSTEM_CURL_TLS)
    list(APPEND SRCS curl_tls.c)
    list(APPEND DEPS mbedtls)
  endif()
  if(CONFIG_SYSTEM_CURL_COMPRESSED)
    list(APPEND DEPS zlib)
    list(APPEND INCDIR ${NUTTX_APPS_DIR}/system/zlib/zlib)
  endif()

  nuttx_add_application(
    NAME
    ${CONFIG_SYSTEM_CURL_PROGNAME}
    SRCS
    ${SRCS}
    INCLUDE_DIRECTORIES
    ${INCDIR}
    DEPENDS
    ${DEPS}
    STACKSIZE
    ${CONFIG_SYSTEM_CURL_STACKSIZE}
    PRIORITY
    ${CONFIG_SYSTEM_CURL_PRIORITY})
endif()
