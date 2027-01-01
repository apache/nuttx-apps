#!/usr/bin/env bash
############################################################################
# apps/games/sega_genesis/tools/test_xbox.sh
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

# @file test_xbox.sh
# @brief Run controller and keyboard tests against the NuttX input headers.

# Run from the Genesis directory after building the Musashi sources.
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/nuttx"
ln -s "$(realpath ../../../nuttx/include/nuttx/input)" "$work/nuttx/input"
printf '#define FAR\n#define CODE\n#define begin_packed_struct\n#define end_packed_struct __attribute__((packed))\n#define CONFIG_INPUT_KEYBOARD 1\n' > "$work/nuttx/config.h"
printf 'struct lib_instream_s; struct lib_outstream_s;\n' > "$work/nuttx/streams.h"
  cc -O2 -ffunction-sections -fdata-sections -Isrc -Isrc/musashi-build \
    -I"$work" -DCONFIG_USBHOST_XBOXCONTROLLER -DCONFIG_USBHOST_HIDKBD tools/test_xbox.c \
    -Wl,--gc-sections,--wrap=open,--wrap=read,--wrap=close -o "$work/check"
  "$work/check"
  cc -O2 -ffunction-sections -fdata-sections -Isrc -Isrc/musashi-build \
    -I"$work" -DCONFIG_USBHOST_HIDKBD tools/test_keyboard.c \
    -Wl,--gc-sections,--wrap=read,--wrap=close -o "$work/keyboard"
  "$work/keyboard"
