# ##############################################################################
# apps/netutils/rpmsg_tun/CMakeLists.txt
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

if(CONFIG_NETUTILS_RPMSG_TUN_CLIENT)
  nuttx_add_application(
    NAME
    "rpmsg_tun_client"
    SRCS
    rpmsg_tun_client.c
    rpmsg_tun_util.c
    MODULE
    ${CONFIG_NETUTILS_RPMSG_TUN_CLIENT}
    STACKSIZE
    ${CONFIG_NETUTILS_RPMSG_TUN_STACKSIZE}
    PRIORITY
    ${CONFIG_NETUTILS_RPMSG_TUN_PRIORITY})
endif()

if(CONFIG_NETUTILS_RPMSG_TUN_SERVER)
  nuttx_add_application(
    NAME
    "rpmsg_tun_server"
    SRCS
    rpmsg_tun_server.c
    rpmsg_tun_util.c
    MODULE
    ${CONFIG_NETUTILS_RPMSG_TUN_SERVER}
    STACKSIZE
    ${CONFIG_NETUTILS_RPMSG_TUN_STACKSIZE}
    PRIORITY
    ${CONFIG_NETUTILS_RPMSG_TUN_PRIORITY})
endif()
