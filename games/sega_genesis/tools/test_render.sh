#!/usr/bin/env bash
############################################################################
# apps/games/sega_genesis/tools/test_render.sh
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

# @file test_render.sh
# @brief Check indexed composition and page reuse without a cartridge or LCD.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/nuttx/video"
touch "$work/nuttx/config.h"
cp tools/fb_host.h "$work/nuttx/video/fb.h"
flags=(-O2 -g -Isrc -I"$work" -ffunction-sections -fdata-sections
       "-Wl,--gc-sections" -fno-strict-aliasing "-fsanitize=address,undefined"
       -fno-sanitize-recover=all -no-pie)
check() {
  local name=$1
  shift
  cc "${flags[@]}" "$@" "tools/test_$name.c" -o "$work/$name"
  "$work/$name"
}
check pace
check sound z80/z80.c
check raster src/genesis_vdp.c -Wl,--wrap=ioctl
flip() {
  check flip src/genesis_vdp.c -Wl,--wrap=ioctl -DCONFIG_GAMES_SEGA_GENESIS_DMA2D \
    -DCONFIG_ARCH_CHIP_STM32H743XI -DCONFIG_STM32_LTDC
}
flip
check scale
check rom_bus
check blocks
flags+=(-DCONFIG_GAMES_SEGA_GENESIS_FAST_RENDER)
flip
check scale
check bands
check bands -DCONFIG_GAMES_SEGA_GENESIS_PIPELINE
check raster src/genesis_vdp.c -Wl,--wrap=ioctl
for size in 0 64 65536 131072; do
  check compositor -DCONFIG_GAMES_SEGA_GENESIS_CACHE_SIZE="$size"
done
