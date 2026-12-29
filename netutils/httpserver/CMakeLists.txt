# ##############################################################################
# apps/netutils/httpserver/CMakeLists.txt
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

if(CONFIG_NETUTILS_HTTPSERVER)
  set(SRCS http_server.c)

  if(CONFIG_NETUTILS_HTTPSERVER_FS)
    list(APPEND SRCS http_fs.c)
  endif()

  if(CONFIG_NETUTILS_HTTPSERVER_MULTIPART)
    list(APPEND SRCS http_multipart.c)
  endif()

  if(CONFIG_NETUTILS_HTTPSERVER_TLS)
    list(APPEND SRCS http_tls.c)
    nuttx_add_dependencies(TARGET apps DEPENDS mbedtls)
  endif()

  if(CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET)
    list(APPEND SRCS http_websocket.c)
  endif()

  target_sources(apps PRIVATE ${SRCS})
endif()
