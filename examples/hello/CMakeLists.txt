# ##############################################################################
# apps/examples/hello/CMakeLists.txt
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

set(HELLO_HEAPSIZE_ARG)
if(CONFIG_EXAMPLES_HELLO_HEAPSIZE)
  set(HELLO_HEAPSIZE_ARG HEAPSIZE ${CONFIG_EXAMPLES_HELLO_HEAPSIZE})
endif()

if(CONFIG_EXAMPLES_HELLO)
  if(CONFIG_EXAMPLES_HELLO_RESTRICTED)
    nuttx_add_application(
      NAME
      ${CONFIG_EXAMPLES_HELLO_PROGNAME}
      SRCS
      hello_main.c
      STACKSIZE
      ${CONFIG_EXAMPLES_HELLO_STACKSIZE}
      ${HELLO_HEAPSIZE_ARG}
      PRIORITY
      ${CONFIG_EXAMPLES_HELLO_PRIORITY}
      MODULE
      ${CONFIG_EXAMPLES_HELLO}
      UID
      0
      GID
      0
      MODE
      484)
  else()
    nuttx_add_application(
      NAME
      ${CONFIG_EXAMPLES_HELLO_PROGNAME}
      SRCS
      hello_main.c
      STACKSIZE
      ${CONFIG_EXAMPLES_HELLO_STACKSIZE}
      ${HELLO_HEAPSIZE_ARG}
      PRIORITY
      ${CONFIG_EXAMPLES_HELLO_PRIORITY}
      MODULE
      ${CONFIG_EXAMPLES_HELLO})
  endif()
endif()
