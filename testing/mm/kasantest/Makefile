############################################################################
# apps/testing/mm/kasantest/Makefile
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

# KASan validity test

MAINSRC   = kasantest.c
PROGNAME  = kasantest
PRIORITY  = $(CONFIG_TESTING_KASAN_PRIORITY)
STACKSIZE = $(CONFIG_TESTING_KASAN_STACKSIZE)

CFLAGS += -Wno-error
CFLAGS += -Wno-array-bounds -Wno-free-nonheap-object
CFLAGS += -Wno-unused-value -Wno-unused-variable
CFLAGS += -fno-builtin "-O0"

# -Wuse-after-free and -Wstringop-overflow exist only in GCC, and Clang warns
# about the -Wno- forms (-Wunknown-warning-option).  -Wno-unknown-warning-option
# does not help: GCC does not know it either, and kasantest always emits other
# diagnostics, so GCC then prints a note about it.  Not every GCC toolchain
# selects ARCH_TOOLCHAIN_GCC (the RISC-V GNU toolchains select only
# ARCH_TOOLCHAIN_GNU), so leave the flags out only for the Clang toolchains.

ifeq ($(CONFIG_ARCH_TOOLCHAIN_CLANG)$(CONFIG_ARCH_TOOLCHAIN_ARMCLANG),)
CFLAGS += -Wno-use-after-free -Wno-stringop-overflow
endif

include $(APPDIR)/Application.mk
