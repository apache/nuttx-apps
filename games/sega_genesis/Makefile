############################################################################
# apps/games/sega_genesis/Makefile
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

# @file Makefile
# @brief Build the launcher and generate Musashi tables in a private directory.

include $(APPDIR)/Make.defs

# Local to this app, including the Musashi opcode handlers.
CFLAGS += -O2 -fno-strict-aliasing -mno-unaligned-access
MUSASHI_BUILD := src/musashi-build
PROGNAME = sega
PRIORITY = $(CONFIG_GAMES_SEGA_GENESIS_PRIORITY)
STACKSIZE = $(CONFIG_GAMES_SEGA_GENESIS_STACKSIZE)
MODULE = $(CONFIG_GAMES_SEGA_GENESIS)
MAINSRC = sega_main.c
CFLAGS += -I$(APPDIR)/games/sega_genesis/src
CSRCS = z80/z80.c src/genesis_menu.c src/genesis_launch.c
CSRCS += src/genesis_musashi.c src/genesis_vdp.c src/genesis_render.c
CSRCS += $(MUSASHI_BUILD)/m68kcpu.c $(MUSASHI_BUILD)/m68kops.c
CFLAGS += -I$(APPDIR)/games/sega_genesis/$(MUSASHI_BUILD)

# Genesis uses the original 68000. Select the CPU via Musashi's own options.
CFLAGS += -DM68K_EMULATE_010=0 -DM68K_EMULATE_EC020=0 -DM68K_EMULATE_020=0
CFLAGS += -DM68K_EMULATE_030=0 -DM68K_EMULATE_040=0 -DM68K_EMULATE_PMMU=0

ifeq ($(CONFIG_GAMES_SEGA_GENESIS_DISPATCH),y)
CFLAGS += -DGENESIS_FAST_DISPATCH
ifeq ($(CONFIG_GAMES_SEGA_GENESIS_BLOCKS),y)
CFLAGS += -DGENESIS_BLOCKS
endif
endif

ifeq ($(CONFIG_GAMES_SEGA_GENESIS_TCM),y)
CFLAGS += -include $(APPDIR)/games/sega_genesis/src/genesis_tcm.h
endif

include $(APPDIR)/Application.mk

# Make.dep may omit the source directory for nested headers. Rebuild all
# local objects on interface changes, including changes to the Z80 ABI.

$(COBJS) $(MAINCOBJ): $(TOPDIR)/include/nuttx/config.h Makefile \
                       $(wildcard src/*.h) z80/z80.h

# Patch only the build copy. The stamp serializes host code generation
# before target compilation even when make runs parallel jobs.

MUSASHI_READY := $(MUSASHI_BUILD)/.ready
CORE_READY := .cores-ready

$(CORE_READY): tools/prepare_cores.sh patches/z80-core.patch
	$(Q) bash tools/prepare_cores.sh
	$(Q) touch $@

z80/z80.c z80/z80.h: $(CORE_READY)

$(MUSASHI_READY): $(CORE_READY) Makefile patches/musashi-core.patch
	$(Q) mkdir -p $(MUSASHI_BUILD)/softfloat
	$(Q) cp musashi/m68k*.[ch] $(MUSASHI_BUILD)/
	$(Q) cp musashi/softfloat/* $(MUSASHI_BUILD)/softfloat/
	$(Q) patch -s --batch -F0 -p1 -d $(MUSASHI_BUILD) < patches/musashi-core.patch
	$(Q) cd $(MUSASHI_BUILD) && $(HOSTCC) -o m68kmake m68kmake.c && ./m68kmake
	$(Q) touch $@

context:: $(MUSASHI_READY)
$(PREFIX).depend $(COBJS): $(MUSASHI_READY)
$(MUSASHI_BUILD)/m68kcpu.c $(MUSASHI_BUILD)/m68kops.c: | $(MUSASHI_READY)

clean::
	$(Q) rm -rf src/musashi-build

distclean::
	$(Q) if test -f musashi/.genesis-generated; then rm -rf musashi; fi
	$(Q) if test -f z80/.genesis-generated; then rm -rf z80; fi
	$(Q) rm -rf .downloads $(CORE_READY)
