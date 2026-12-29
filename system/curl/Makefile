############################################################################
# apps/system/curl/Makefile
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

# curl built-in application info

PROGNAME  = $(CONFIG_SYSTEM_CURL_PROGNAME)
PRIORITY  = $(CONFIG_SYSTEM_CURL_PRIORITY)
STACKSIZE = $(CONFIG_SYSTEM_CURL_STACKSIZE)
MODULE    = $(CONFIG_SYSTEM_CURL)

# curl command

MAINSRC = curl_main.c

ifeq ($(CONFIG_SYSTEM_CURL_TLS),y)
CSRCS = curl_tls.c
endif

ifeq ($(CONFIG_SYSTEM_CURL_COMPRESSED),y)
CFLAGS += ${INCDIR_PREFIX}$(APPDIR)/system/zlib/zlib
endif

include $(APPDIR)/Application.mk
