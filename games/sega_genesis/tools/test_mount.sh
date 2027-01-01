#!/usr/bin/env bash
############################################################################
# apps/games/sega_genesis/tools/test_mount.sh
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

# @file test_mount.sh
# @brief Test the SD browser against a temporary cartridge directory.

set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/nuttx" "$work/library" "$work/library/dir.gen"
touch "$work/nuttx/config.h" "$work/library/invalid.gen" "$work/library/README.txt"
# No commercial image is needed to exercise region and extension handling.
# Retain the three-image invocation for optional cartridge regressions.

python3 - "$work/library" <<'PY'
import sys
from pathlib import Path

library = Path(sys.argv[1])
rom = bytearray(1024)
rom[:8] = bytes.fromhex('00ffff00 00000200')
rom[256:260] = b'SEGA'
rom[512:514] = b'\x60\xfe'
for name, region in [('a Test.MD', b'E'), ('B.gen', b'U'),
                     ('c.BIN', b'J'), ('demo.gen', b'U')]:
    rom[0x1f0:0x200] = region.ljust(16)
    (library / name).write_bytes(rom)
PY

if [ "$#" -eq 3 ]; then
  cp "$1" "$work/library/a Test.MD"
  cp "$2" "$work/library/B.gen"
  cp "$3" "$work/library/c.BIN"
elif [ "$#" -ne 0 ]; then
  echo "Usage: $0 [pal-image ntsc-image ntsc-image]" >&2
  exit 2
fi

cc -O2 -Isrc -I"$work" tools/test_mount.c sega_main.c src/genesis_launch.c \
  -Wl,--wrap=statfs,--wrap=mkdir,--wrap=mount,--wrap=open,--wrap=opendir -o "$work/test"
"$work/test" "$work/library"
echo 'PASS: sorted scan, renamed games, generic ROM, return, busy, mount errors'
