############################################################################
# apps/testing/net/webclient/Makefile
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

PROGNAME  = cmocka_webclient
PRIORITY  = $(CONFIG_TESTING_WEBCLIENT_PRIORITY)
STACKSIZE = $(CONFIG_TESTING_WEBCLIENT_STACKSIZE)
MODULE    = $(CONFIG_TESTING_WEBCLIENT)

MAINSRC = webclient_test.c
CSRCS   = webclient_script.c webclient_answers.c webclient_server.c
CSRCS  += webclient_framing.c webclient_protocol.c webclient_units.c

# The unit tests use the private functions of the library

CFLAGS += ${INCDIR_PREFIX}$(APPDIR)/netutils/webclient_ng

include $(APPDIR)/Application.mk
