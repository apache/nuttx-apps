/****************************************************************************
 * apps/games/sega_genesis/tools/test_wait.c
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/**
 * @file test_wait.c
 * @brief Test RAM polling loops and the cycle budget for polling loops.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "genesis_wait.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  /* Relocate the same RAM poll. Never accelerate MMIO, odd addresses,
   * truncated opcodes or a branch that does not return to the compare.
   */

  unsigned char rom[512] =
  {
    0
  };

  const unsigned char code[] =
  {
    0xb6, 0x79, 0, 0xff, 0x12, 0x34, 0x67, 0xf8
  };

  for (unsigned pc = 0; pc <= sizeof rom - sizeof code; pc += 2)
    {
      memcpy(rom + pc, code, sizeof code);
      assert(genesis_poll_size(rom, sizeof rom, pc) == 6);
      assert(!genesis_poll_size(rom, pc + 7, pc));
      rom[pc + 3] = 0xc0;
      assert(!genesis_poll_size(rom, sizeof rom, pc));
      rom[pc + 3] = 0xff;
      rom[pc + 5] |= 1;
      assert(!genesis_poll_size(rom, sizeof rom, pc));
      rom[pc + 5] &= ~1;
      rom[pc + 7] = 0xfc;
      assert(!genesis_poll_size(rom, sizeof rom, pc));
    }

  assert(!genesis_poll_size(rom, sizeof rom, 0xffffffffu));

  /* The caller can resolve (An), but the static API cannot. */

  unsigned char pair[] =
  {
    0xb6, 0x13, 0x66, 0xfc
  };

  int reg;

  assert(!genesis_poll_size(pair, sizeof pair, 0));
  assert(genesis_decode_poll(pair, sizeof pair, 0, &reg) == 2 && reg == 3);
  assert(!genesis_decode_poll(pair, 3, 0, &reg));
  assert(!genesis_decode_poll(pair, sizeof pair, 1, &reg));
  pair[1] = 0x1b; /* Postincrement. */
  assert(!genesis_decode_poll(pair, sizeof pair, 0, &reg));
  pair[1] = 0x23; /* Predecrement. */
  assert(!genesis_decode_poll(pair, sizeof pair, 0, &reg));

  /* BTST #7 reads one byte, including at odd RAM addresses. */

  unsigned char bits[] =
  {
    8, 0x39, 0, 7, 0, 0xff, 3, 0xb1, 0x67, 0xf6
  };

  assert(genesis_poll_size(bits, sizeof bits, 0) == 8);
  for (size_t size = 0; size < sizeof bits; size++)
    {
      assert(!genesis_poll_size(bits, size, 0));
    }

  bits[5] = 0xc0; /* VDP. */
  assert(!genesis_poll_size(bits, sizeof bits, 0));
  unsigned char short_ram[] =
  {
    8, 0x38, 0, 7, 0xe0, 7, 0x66, 0xf8
  };

  assert(genesis_poll_size(short_ram, sizeof short_ram, 0) == 6);
  short_ram[4] = 0x7f;
  assert(!genesis_poll_size(short_ram, sizeof short_ram, 0));
  unsigned char indirect[] =
  {
    8, 0x13, 0, 7, 0x67, 0xfa
  };

  assert(!genesis_poll_size(indirect, sizeof indirect, 0));
  for (unsigned op = 0; op < 256; op++)
    {
      indirect[1] = op;
      unsigned len
          = genesis_decode_poll(indirect, sizeof indirect, 0, &reg);
      if (op >= 0x10 && op < 0x18)
        {
          assert(len == 4 && reg == (int)(op & 7));
        }
      else
        {
          assert(!len); /* Includes BCHG, BCLR, BSET and updating modes. */
        }

      assert(!genesis_decode_poll(indirect, 5, 0, &reg));
    }

  for (int n = -32; n <= 512; n++)
    {
      for (int first = 4; first <= 24; first += 2)
        {
          int ref = n;
          int left = n - genesis_wait_cycles(n, first, 10);

          while (ref >= first + 10)
            {
              ref -= first + 10;
            }

          assert(left == ref);
        }
    }

  puts("PASS ROM guards and whole-pair cycle accounting");
}
