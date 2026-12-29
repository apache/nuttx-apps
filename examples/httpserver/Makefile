############################################################################
# apps/examples/httpserver/Makefile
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

# HTTP server example

MAINSRC = httpserver_main.c

ifeq ($(CONFIG_EXAMPLES_HTTPSERVER_TASKS),y)
CSRCS += httpserver_tasks.c
endif

ifeq ($(CONFIG_EXAMPLES_HTTPSERVER_IO),y)
CSRCS += httpserver_io.c
endif

ifeq ($(CONFIG_EXAMPLES_HTTPSERVER_NETWORK),y)
CSRCS += httpserver_network.c
endif

ifeq ($(CONFIG_EXAMPLES_HTTPSERVER_FILES),y)
CSRCS += httpserver_files.c
endif

ifeq ($(CONFIG_EXAMPLES_HTTPSERVER_SHELL),y)
CSRCS += httpserver_shell.c
endif

ifeq ($(CONFIG_EXAMPLES_HTTPSERVER_TLS),y)
CSRCS += httpserver_tls.c
endif

PROGNAME = $(CONFIG_EXAMPLES_HTTPSERVER_PROGNAME)
PRIORITY = $(CONFIG_EXAMPLES_HTTPSERVER_PRIORITY)
STACKSIZE = $(CONFIG_EXAMPLES_HTTPSERVER_STACKSIZE)
MODULE = $(CONFIG_EXAMPLES_HTTPSERVER)

# The files of the page

PAGES = index.html style.css app.js logo.svg
PAGEINCS = $(PAGES:%=%.gz.inc)

%.gz.inc: pages/% $(TOPDIR)/tools/mkfsdata.py
	$(Q) python3 $(TOPDIR)/tools/mkfsdata.py --inc $< -o $@ --gzip

context:: $(PAGEINCS)

distclean::
	$(call DELFILE, $(PAGEINCS))

include $(APPDIR)/Application.mk
