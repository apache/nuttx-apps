#!/usr/bin/env bash
############################################################################
# apps/testing/net/webclient/cbmc/run.sh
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

# Prove properties of netutils/webclient_ng/webclient_parser.c with CBMC
# (https://www.cprover.org/cbmc/, version 6).  parser_proof.c has the
# properties and includes the parser itself, not a copy.  This is not a part
# of the build of NuttX, and needs no configuration.
#
#   ./run.sh              all proofs, 2 at the same time
#   ./run.sh step split   only the ones with such a name
#   LINE=200 ./run.sh step-header
#
# Environment:
#
#   LINE  CONFIG_WEBCLIENT_MAXHTTPLINE, default 28: this is enough for each
#         line that the parser itself needs.  It is also a size without
#         padding behind the line in struct webclient_parser_s, which would
#         hide an access behind it.
#   MAXH  CONFIG_WEBCLIENT_MAXHEADERS, default 65536
#   JOBS  How many run at the same time, default 2
#   OUT   The directory for the logs, default ./out
#   CBMC  The program, default cbmc
#
# What the proofs show together:
#
# - proof_init: a new parser is in a valid state (see valid_state()).
# - proof_step: from any valid state, webclient_parser_next() with one byte,
#   and with none, makes no access outside of an object, has no undefined
#   behavior that CBMC checks, ends, gives only events with valid strings,
#   and leaves a valid state.  In the states of a body the same for each
#   number of bytes up to 2^48.  So this is true for answers of each length
#   if the data comes byte by byte, not only up to a limit.
# - proof_split and proof_fold: a call with two bytes has the same result as
#   two calls with one byte: the returned value, the used bytes, the event
#   with the place of its strings or data, and the parser after it.
# - The bytes of the body are never more than Content-Length, and the end of
#   the connection is only a success if they are exactly as many.
# - proof_error: an error stays.
# - proof_number: the numbers are right, or an error if they are too large.
#
# Not a part of it: a call with more than two bytes in the states that read
# lines as one proof (the loop does the same for each byte), and the string
# functions of NuttX: CBMC has its own models of them.
#
# All proofs pass for LINE=28, with CBMC 6.11.0 and less than 3 GB of memory
# for each one.  For LINE=200, the default of the library, "init", "empty",
# "eof", "step" and "error" pass too.  There, "step-fold" and "error" need
# about 21 GB each, and "step-fold" takes more than an hour.  "split" and
# "number" were only done for 28.

set -u

cd "$(dirname "$0")" || exit 1

LINE=${LINE:-28}
MAXH=${MAXH:-65536}
JOBS=${JOBS:-2}
OUT=${OUT:-out}
CBMC=${CBMC:-cbmc}
APPS=../../../..

# The name of a proof, its function, and its definitions

list_proofs()
{
  echo "init proof_init"
  echo "empty proof_step -DPROOF_LEN=0"

  for state in status interim header fold chunk_size chunk_end trailer; do
    name=PARSER_$(echo $state | tr a-z A-Z)
    echo "step-$state proof_step -DPROOF_LEN=1 -DPROOF_STATE=$name"
    if [ $state != fold ]; then
      echo "split-$state proof_split -DPROOF_STATE=$name"
    fi
  done

  # After a header line only a space (32) or a tab (9) continues it

  fold="-DPROOF_STATE=PARSER_FOLD"
  echo "split-fold-space proof_split $fold -DPROOF_FIRST=32"
  echo "split-fold-tab proof_split $fold -DPROOF_FIRST=9"
  echo "split-fold-end proof_fold $fold"

  for state in body_chunk body_length body_close done; do
    name=PARSER_$(echo $state | tr a-z A-Z)
    echo "step-$state proof_step -DPROOF_STATE=$name"
  done

  echo "error proof_error"
  echo "eof proof_eof"
  echo "number-10 proof_number -DPROOF_BASE=10"
  echo "number-16 proof_number -DPROOF_BASE=16"
}

# All loops end after a round for each character of the line, and the loop
# of webclient_parser_next() after one for each byte and one for the END
# event.  --unwinding-assertions checks that these limits are high enough.

run_proof()
{
  local name=$1
  local function=$2
  local log=$OUT/$name.log
  local begin=$SECONDS
  local rounds=3

  shift 2
  if [ "$function" = proof_split ]; then
    rounds=4
  fi

  if "$CBMC" parser_proof.c --function "$function" "$@" \
    -DASSUME=__CPROVER_assume -DSAME_OBJECT=__CPROVER_same_object \
    -DCONFIG_WEBCLIENT_MAXHTTPLINE="$LINE" \
    -DCONFIG_WEBCLIENT_MAXHEADERS="$MAXH" \
    -I../host/include -I$APPS/include -I$APPS/netutils/webclient_ng \
    --unwind $((LINE + 1)) --unwindset webclient_parser_next.0:$rounds \
    --unwinding-assertions --bounds-check --pointer-check \
    --pointer-overflow-check --signed-overflow-check \
    --undefined-shift-check --div-by-zero-check --conversion-check \
    --slice-formula --sat-solver cadical > "$log" 2>&1 &&
    grep -q "^VERIFICATION SUCCESSFUL" "$log"; then
    echo "PASS $name, $((SECONDS - begin)) s"
  else
    echo "FAIL $name, $((SECONDS - begin)) s, see $log"
    grep -E ": FAILURE$|out of memory|^file .* error:" "$log"
    return 1
  fi
}

if [ "${1:-}" = --one ]; then
  shift
  run_proof "$@"
  exit
fi

"$CBMC" --version || exit 1
mkdir -p "$OUT"
export LINE MAXH OUT CBMC

if [ $# -gt 0 ]; then
  proofs=$(list_proofs | grep -E "^[^ ]*($(IFS='|'; echo "$*"))")
else
  proofs=$(list_proofs)
fi

if [ -z "$proofs" ]; then
  echo "There is no such proof"
  exit 1
fi

if echo "$proofs" | xargs -P "$JOBS" -L 1 ./run.sh --one; then
  echo "All proofs pass: LINE=$LINE MAXH=$MAXH"
else
  echo "Some proofs failed"
  exit 1
fi
