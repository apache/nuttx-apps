/****************************************************************************
 * apps/games/sega_genesis/tools/test_scale.c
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
 * @file test_scale.c
 * @brief Check scaled pixels, buffer boundaries and DMA alignment.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdalign.h>
#include <stdio.h>
#include "genesis_scale.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static alignas(4) uint8_t src[224][320];
static uint32_t band[8 * 1024 / 4 + 2];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void check(unsigned rw, unsigned rh, unsigned pw, unsigned ph,
                  unsigned w, unsigned h)
{
  struct genesis_viewport v = genesis_fit(pw, ph, rw, rh);

  assert(v.w == w && v.h == h);
  assert(v.x == (pw - w) / 2 && v.y == (ph - h) / 2);
  assert(!(v.pitch % 4) && v.pitch <= 1024 && v.pitch >= w + (v.x & 1));
  assert((v.x & ~1u) + v.pitch <= pw);
  for (unsigned width = 256; width <= 320; width += 64)
    {
      for (unsigned y = 0; y < h; y += 8)
        {
          unsigned n = genesis_band_rows(y, h);

          assert(n && n <= 8 && y + n <= h && v.y + y + n <= ph);
          band[0] = band[1 + n * v.pitch / 4] = 123;
          genesis_band(band + 1, src[0], width, y, n, v);
          for (unsigned j = 0; j < n; j++)
            {
              for (unsigned i = 0; i < v.pitch; i++)
                {
                  unsigned x = i - (v.x & 1);
                  unsigned expected
                      = x < w ? src[(y + j) * 224 / h][x * width / w] : 0;
                  assert(((uint8_t *)(band + 1))[j * v.pitch + i]
                         == expected);
                }
            }

          assert(band[0] == 123 && band[1 + n * v.pitch / 4] == 123);
        }
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  for (unsigned y = 0; y < 224; y++)
    {
      for (unsigned x = 0; x < 320; x++)
        {
          src[y][x] = (x * 13 + y * 79) % 251;
        }
    }

  check(320, 240, 1024, 600, 320, 240);
  check(640, 480, 1024, 600, 640, 480);
  check(800, 640, 1024, 768, 800, 640);
  check(800, 640, 1024, 600, 750, 600);
  check(800, 640, 800, 480, 600, 480);
  check(1024, 768, 1024, 768, 1024, 768);
  check(1024, 768, 1024, 600, 800, 600);
  check(1024, 768, 800, 480, 640, 480);
  check(1024, 600, 1024, 600, 1024, 600);
  check(1024, 600, 800, 480, 800, 468);
  check(1024, 600, 480, 272, 464, 272);
  check(1024, 600, 640, 301, 513, 301);
  puts("PASS centered H32/H40, all pixels, DMA bounds and guards");
}
