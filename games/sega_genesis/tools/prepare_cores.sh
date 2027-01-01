#!/usr/bin/env bash
############################################################################
# apps/games/sega_genesis/tools/prepare_cores.sh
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

# Prepare immutable inputs for the NuttX build and standalone host tests.
# For offline builds, point GENESIS_DOWNLOADS at a pre-populated cache.

set -euo pipefail
cd "$(dirname "$0")/.."
cache=${GENESIS_DOWNLOADS:-.downloads}
mkdir -p "$cache"
tmp=$(mktemp -d .cores.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT

fetch()
{
  local name=$1 url=$2 hash=$3
  if [[ ! -f $cache/$name ]]; then
    curl -fsSL --proto '=https' --proto-redir '=https' --retry 2 \
      -o "$tmp/$name" "$url"
    printf '%s  %s\n' "$hash" "$tmp/$name" | sha256sum -c -
    mv "$tmp/$name" "$cache/$name"
  fi

  printf '%s  %s\n' "$hash" "$cache/$name" | sha256sum -c -
}

# Only select source files. Do not unpack examples or test programs.

mrev=313ebf1bd9f4d0d93341eb5ce21fd8a119e9dbdd
archive=musashi-$mrev.tar.gz
fetch "$archive" "https://codeload.github.com/kstenerud/Musashi/tar.gz/$mrev" \
  8bed9e28e7e5377256d41aff80a99c9e917a24e7392d9219e1c45c40ad4000e5
mkdir "$tmp/musashi" "$tmp/z80"
tar -xzf "$cache/$archive" -C "$tmp/musashi" --strip-components=1 \
  --wildcards "Musashi-$mrev/m68k*.[ch]" "Musashi-$mrev/softfloat/*"

# The Z80 project also hosts test images. Retrieve only the two source
# files and their MIT license, never its full test suite.

zrev=d64fe10a2274e5e40019b1086bf7d8990cbc5f23
url=https://raw.githubusercontent.com/superzazu/z80/$zrev
fetch "$zrev-z80.c" "$url/z80.c" \
  d82e99d025b4ec0d0d0dac29ef83e4bb41c7d2fc15592e13be4057bbf17f0698
fetch "$zrev-z80.h" "$url/z80.h" \
  d27e46daf7d3c661ace78918fe5315632bc82c79e351126709c541b80e01f5aa
fetch "$zrev-LICENSE" "$url/LICENSE" \
  e1fe7a1f2c90220ad9eff4bdcd3b4059f3897101bcd924c208bfcbe8c38ca6d5
for file in z80.c z80.h LICENSE; do
  cp "$cache/$zrev-$file" "$tmp/z80/$file"
done
patch -s --batch -F0 -p1 -d "$tmp/z80" < patches/z80-core.patch

# Never replace a developer checkout or an unmanaged source directory.

for core in musashi z80; do
  if [[ -e $core && ! -f $core/.genesis-generated ]]; then
    echo "Refusing to overwrite unmanaged $core" >&2
    exit 1
  fi
done
for core in musashi z80; do
  touch "$tmp/$core/.genesis-generated"
  if [[ -d $core ]]; then
    mv "$core" "$tmp/old-$core"
  fi
  mv "$tmp/$core" "$core"
done
