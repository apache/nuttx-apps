############################################################################
# apps/netutils/rpmsg_tun/Makefile
#
# SPDX-License-Identifier: Apache-2.0
#
# Licensed to the Apache Software Foundation (ASF) under one or more
# contributor license agreements.  See the NOTICE file distributed with
# this work for additional information regarding copyright ownership.  The
# ASF licenses this file to you under the Apache License, Version 2.0 (the
# "License"); you may not use this file except in compliance with the
# License.  You may obtain a copy of the License at
#
#   http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
# License for the specific language governing permissions and limitations
# under the License.
#
############################################################################

include $(APPDIR)/Make.defs

ifneq ($(CONFIG_NETUTILS_RPMSG_TUN_CLIENT),)
  PROGNAME  += rpmsg_tun_client
  MAINSRC   += rpmsg_tun_client.c
  MODULE    += $(CONFIG_NETUTILS_RPMSG_TUN_CLIENT)
  PRIORITY  += $(CONFIG_NETUTILS_RPMSG_TUN_PRIORITY)
  STACKSIZE += $(CONFIG_NETUTILS_RPMSG_TUN_STACKSIZE)
endif

ifneq ($(CONFIG_NETUTILS_RPMSG_TUN_SERVER),)
  PROGNAME  += rpmsg_tun_server
  MAINSRC   += rpmsg_tun_server.c
  MODULE    += $(CONFIG_NETUTILS_RPMSG_TUN_SERVER)
  PRIORITY  += $(CONFIG_NETUTILS_RPMSG_TUN_PRIORITY)
  STACKSIZE += $(CONFIG_NETUTILS_RPMSG_TUN_STACKSIZE)
endif

CSRCS += rpmsg_tun_util.c

include $(APPDIR)/Application.mk
