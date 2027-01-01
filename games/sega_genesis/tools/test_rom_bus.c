/****************************************************************************
 * apps/games/sega_genesis/tools/test_rom_bus.c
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
 * @file test_rom_bus.c
 * @brief Verify cartridge byte order, bounded fills and replacement.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdalign.h>
#include <stdio.h>
#include <stdlib.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define GENESIS_FAST_DISPATCH
#define GENESIS_COUNT_ROM_FILLS

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_rom_bus.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  for (unsigned skew = 0; skew < 4; ++skew)
    {
      for (unsigned size = 1; size < 100; ++size)
        {
          uint8_t *raw = malloc(size + skew);

          assert(raw);
          uint8_t *p = raw + skew;

          genesis_rom_reset();
          for (unsigned i = 0; i < size; ++i)
            {
              p[i] = i * 59 + size;
            }

          for (unsigned i = 0; i < size; ++i)
            {
              assert(genesis_rom8(p, size, i) == p[i]);
              if (i + 1 < size)
                {
                  assert(genesis_rom16(p, size, i)
                         == (p[i] * 256u + p[i + 1]));
                }

              if (i + 3 < size)
                {
                  assert(genesis_rom32(p, size, i)
                         == ((uint32_t)p[i] << 24 | (uint32_t)p[i + 1] << 16
                             | (uint32_t)p[i + 2] << 8 | p[i + 3]));
                }
            }

          free(raw);
        }
    }

  static alignas(4) uint8_t rom[16384];

  rom[0] = 15;
  rom[8192] = 42;
  genesis_rom_reset();
  for (unsigned i = 0; i < 1000; i++)
    {
      assert(genesis_rom32(rom, sizeof(rom), 0) == 0x0f000000u);
    }

  assert(g_rom_fills == 1);
  assert(genesis_rom8(rom, sizeof(rom), 8192) == 42);
  assert(genesis_rom8(rom, sizeof(rom), 0) == 15);
  assert(g_rom_fills == 3);
  rom[0] = 17;
  genesis_rom_reset();
  assert(genesis_rom8(rom, sizeof(rom), 0) == 17);
  puts(
      "PASS ROM alignment, tails, hot reads, collisions "
      "and cartridge reset");
  return 0;
}
