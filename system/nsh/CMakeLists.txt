# ##############################################################################
# apps/system/nsh/CMakeLists.txt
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

if(CONFIG_SYSTEM_NSH)
  set(NSH_HEAPSIZE_ARG)
  if(CONFIG_SYSTEM_NSH_HEAPSIZE)
    set(NSH_HEAPSIZE_ARG HEAPSIZE ${CONFIG_SYSTEM_NSH_HEAPSIZE})
  endif()

  nuttx_add_application(
    MODULE
    ${CONFIG_SYSTEM_NSH}
    NAME
    ${CONFIG_SYSTEM_NSH_PROGNAME}
    STACKSIZE
    ${CONFIG_SYSTEM_NSH_STACKSIZE}
    ${NSH_HEAPSIZE_ARG}
    PRIORITY
    ${CONFIG_SYSTEM_NSH_PRIORITY}
    SRCS
    nsh_main.c)

  nuttx_add_application(
    MODULE
    ${CONFIG_SYSTEM_NSH}
    NAME
    sh
    STACKSIZE
    ${CONFIG_SYSTEM_NSH_STACKSIZE}
    ${NSH_HEAPSIZE_ARG}
    PRIORITY
    ${CONFIG_SYSTEM_NSH_PRIORITY}
    SRCS
    sh_main.c)

endif()
