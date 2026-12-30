#!/usr/bin/env bash
############################################################################
# apps/testing/net/webclient/host/coverage.sh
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

# Used by "make coverage": run the programs in a directory that were built
# for it, and show which lines and branches of the library they reach.
#
#   coverage.sh DIRECTORY LIBRARY PROGRAM...
#
# LLVM is a prefix for llvm-profdata and llvm-cov, for example "xcrun ".

set -e

build=$1
library=$2
shift 2

main=$build/$1
objects=()
for program in "$@"; do
  inputs=()
  case $program in
    replay-*) inputs=("$build/seeds.d/${program#replay-}"/*) ;;
  esac

  LLVM_PROFILE_FILE="$build/$program.profraw" \
    "$build/$program" "${inputs[@]}" > "$build/$program.log" 2>&1
  objects+=(-object "$build/$program")
done

${LLVM}llvm-profdata merge -o "$build/all.profdata" "$build"/*.profraw
${LLVM}llvm-cov report "$main" "${objects[@]}" -instr-profile "$build/all.profdata" \
  -show-branch-summary "$library"/*.c
${LLVM}llvm-cov show "$main" "${objects[@]}" -instr-profile "$build/all.profdata" \
  -show-branches=count "$library"/*.c > "$build/coverage.txt"
echo "All lines: $build/coverage.txt"
