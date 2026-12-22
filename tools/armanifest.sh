#!/usr/bin/env bash
############################################################################
# apps/tools/armanifest.sh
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

# Usage: armanifest.sh MANIFEST OBJECT...
#
# Add objects to a manifest of libapps.a (see ARLOCK and ARBUILD in
# Make.defs).  The manifest is a sorted list of absolute paths.  Like "ar r",
# this only adds, except that objects that no longer exist are dropped.  The
# file is rewritten only if its content changes.

set -e

manifest=$1
shift

mkdir -p "$(dirname "$manifest")"
exec 9> "$manifest.lock"
flock 9

tmp=$manifest.tmp
{
  if [ -f "$manifest" ]; then
    cat "$manifest"
  fi

  for obj in "$@"; do
    case $obj in
      /*) printf '%s\n' "$obj" ;;
      *)  printf '%s/%s\n' "$PWD" "$obj" ;;
    esac
  done
} | LC_ALL=C sort -u | while IFS= read -r obj; do
  if [ -f "$obj" ]; then
    printf '%s\n' "$obj"
  fi
done > "$tmp"

if cmp -s "$tmp" "$manifest"; then
  rm -f "$tmp"
else
  mv -f "$tmp" "$manifest"
fi
