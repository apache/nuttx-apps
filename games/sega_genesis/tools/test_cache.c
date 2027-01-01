/****************************************************************************
 * apps/games/sega_genesis/tools/test_cache.c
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
 * @file test_cache.c
 * @brief Check fixed, heap and uncached rendering using
 *        a Linux host mapping.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <sys/mman.h>
#include "genesis_render.c"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  static struct genesis_vdp_s v;
  const uintptr_t base = CONFIG_GAMES_SEGA_GENESIS_CACHE_START;
  const unsigned bytes = CONFIG_GAMES_SEGA_GENESIS_CACHE_SIZE;
  uint8_t *area = NULL;

  if (base)
    {
      area = mmap((void *)base, 131072, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
      assert(area == (void *)base);
      memset(area, 0xaa, 131072);
    }

  memset(v.vram, 0x73, sizeof(v.vram));
  tile_cache_begin(&v);
  assert((g_tile_cache != NULL) == (bytes != 0));
  if (base && bytes)
    {
      assert(g_tile_cache == area);
    }

  for (unsigned tile = 0; tile < 2048; tile++)
    {
      assert(tile_pixel(&v, tile, 0, 0) == 7);
      assert(tile_pixel(&v, tile, 1, 0) == 3);
    }

  if (area)
    {
      if (bytes)
        {
          assert(area[bytes - 1] == 3);
        }

      for (unsigned i = bytes; i < 131072; ++i)
        {
          assert(area[i] == 0xaa);
        }

      munmap(area, 131072);
    }

  genesis_cache_release(g_tile_cache);
  puts("PASS tile cache bounds and uncached pixels");
}
