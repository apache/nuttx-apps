############################################################################
# apps/testing/libc/net/Makefile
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

PROGNAME  = cmocka_libc_net
PRIORITY  = $(CONFIG_TESTING_CMOCKA_LIBC_NET_PRIORITY)
STACKSIZE = $(CONFIG_TESTING_CMOCKA_LIBC_NET_STACKSIZE)
MODULE    = $(CONFIG_TESTING_CMOCKA_LIBC_NET)

MAINSRC = $(CURDIR)/cm_libc_net_entry.c

CSRCS += src/test_lib_etherntoa.c
CSRCS += src/test_lib_etheraton.c
CSRCS += src/test_lib_htonl.c
CSRCS += src/test_lib_htons.c
CSRCS += src/test_lib_htonq.c
CSRCS += src/test_lib_inetaddr.c
CSRCS += src/test_lib_inetaton.c
CSRCS += src/test_lib_inetntoa.c
CSRCS += src/test_lib_inetntop.c
CSRCS += src/test_lib_inetpton.c
CSRCS += src/test_lib_inetnetwork.c
CSRCS += src/test_lib_base64.c
CSRCS += src/test_lib_getaddrinfo.c
CSRCS += src/test_lib_netdbent.c

CFLAGS += -I$(CURDIR)/include

include $(APPDIR)/Application.mk
