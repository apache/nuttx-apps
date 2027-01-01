/****************************************************************************
 * apps/games/sega_genesis/tools/test_scan.c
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
 * @file test_scan.c
 * @brief Check scanout safety at frame boundaries and during active lines.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdio.h>
#include "genesis_scan.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  struct genesis_window original =
  {
    0x04a000a1, 0x026f0018, 0xc1cb5000, 0x04000403, 600
  };

  struct genesis_window view = genesis_view(original);

  assert(view.x == 0x036001e1 && view.y == 0x01b300d4);
  assert(view.addr == 0xc1ce4140 && view.pitch == 0x04000183
         && view.rows == 224);
  for (unsigned width = 256; width <= 320; width += 64)
    {
      for (unsigned row = 0; row < 224; row++)
        {
          assert(view.addr + row * (view.pitch >> 16) + (384 - width) / 2
                 == original.addr + (188 + row) * 1024
                        + (1024 - width) / 2);
        }
    }

  /* Measured LTDC: 636 lines, layer begins at 24; centered 224 rows. */

  for (unsigned line = 0; line < 636; line++)
    {
      unsigned next = line;
      unsigned wait = 0;

      while (genesis_scan_busy(next, 212, 224))
        {
          next = (next + 1) % 636;
          assert(++wait <= 304);
        }

      for (unsigned dt = 0; dt <= 80; dt++)
        {
          unsigned y = (next + dt) % 636;

          if (y >= 212 && y < 436)
            {
              printf("FAIL start=%u overlap=%u\n", line, y);
              return 1;
            }
        }

      if (line >= 436 || line < 132)
        {
          assert(!wait);
        }
    }

  puts(
      "PASS all 636 start lines, including wrap and "
      "80-line transfer margin");
}
