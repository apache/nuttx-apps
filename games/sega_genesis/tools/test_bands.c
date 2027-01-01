/****************************************************************************
 * apps/games/sega_genesis/tools/test_bands.c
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
 * @file test_bands.c
 * @brief Compare alternating DMA pages against an independent pixel oracle.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdalign.h>
#include <stdio.h>
#include <string.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Debug NuttX libc compares byte by byte. Keep it out of the hot path. */

#define memcmp(...) forbidden_band_memcmp()

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_scale.h"
#undef memcmp

/****************************************************************************
 * Private Data
 ****************************************************************************/

static alignas(32) uint8_t frames[3 * 224 * 320];
static uint8_t pages[2][600 * 1024];
#ifdef CONFIG_GAMES_SEGA_GENESIS_PIPELINE
static unsigned calls;
static unsigned callbacks;
static unsigned fail_at;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Delay the DMA read until after the CPU has filled the alternate slot. */

static int mock_copy(const void *src, void *dst, unsigned pitch,
                     unsigned stride, unsigned width, unsigned height,
                     void (*prepare)(void *), void *arg)
{
  uint8_t snapshot[8192];

  assert(width == pitch && pitch * height <= sizeof(snapshot));
  assert(!((uintptr_t)src & 31));
  memcpy(snapshot, src, pitch * height);
  calls++;
  if (prepare)
    {
      prepare(arg);
      callbacks++;
    }

  assert(!memcmp(snapshot, src, pitch * height));
  if (fail_at == calls)
    {
      return -1;
    }

  for (unsigned j = 0; j < height; j++)
    {
      memcpy((uint8_t *)dst + j * stride, snapshot + j * pitch, width);
    }

  return 0;
}

#  define stm32_dma2d_genesis_pipeline mock_copy

/****************************************************************************
 * Included Files
 ****************************************************************************/

#  include "genesis_pipeline.h"
#else
static uint32_t band[8 * 1024 / 4];
#endif
static alignas(32) uint8_t pixels[224 * 320];
static uint8_t *current = frames;
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
static struct genesis_history history;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static unsigned draw(unsigned page, unsigned width, unsigned w, unsigned h,
                     int reset)
{
  struct genesis_viewport v = genesis_fit(1024, 600, w, h);
  unsigned bytes = 0;

  memcpy(current, pixels, sizeof(pixels));
  if (reset)
    {
      memset(pages[page], 0, sizeof(pages[page]));
    }

#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  const uint8_t *old = genesis_previous(&history, page, width, v, reset);
#endif
#ifdef CONFIG_GAMES_SEGA_GENESIS_PIPELINE
  struct genesis_pipe p =
  {
    .src = current, .old = old, .width = width, .v = v
  };

  calls = callbacks = 0;
  int result
      = genesis_pipeline(&p, pages[page] + v.y * 1024 + (v.x & ~1u), 1024);
  if (fail_at)
    {
      assert(result < 0 && calls == fail_at);
      return 0;
    }

  assert(result == 0 && calls == p.sent && callbacks == calls);
  assert(p.sent + p.reused == (v.h + 7) / 8);
  bytes = p.bytes;
#else
  for (unsigned y = 0; y < v.h; y += 8)
    {
      unsigned rows = genesis_band_rows(y, v.h);
#  ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
      if (genesis_band_equal(current, old, width, y, rows, v.h))
        {
          continue;
        }

#  endif
      genesis_band(band, current, width, y, rows, v);
      for (unsigned j = 0; j < rows; j++)
        {
          memcpy(pages[page] + (v.y + y + j) * 1024 + (v.x & ~1u),
                 (uint8_t *)band + j * v.pitch, v.pitch);
        }

      bytes += rows * v.pitch;
    }

#endif
  for (unsigned y = 0; y < 600; y++)
    {
      for (unsigned x = 0; x < 1024; x++)
        {
          unsigned dx = x - v.x;
          unsigned dy = y - v.y;
          unsigned want
              = dx < v.w && dy < v.h
                    ? pixels[(dy * 224 / v.h) * 320 + dx * width / v.w]
                    : 0;
          assert(pages[page][y * 1024 + x] == want);
        }
    }

#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  current = genesis_commit_page(&history, page, current, width, v);
#endif
  return bytes;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  genesis_history_init(&history, frames, sizeof(pixels));
  for (unsigned width = 256; width <= 320; width += 64)
    {
      for (unsigned x = 0; x < 320; x++)
        {
          pixels[x] = 0x80;
          assert(genesis_band_equal(current, pixels, width, 0, 1, 600)
                 == (x >= width));
          pixels[x] = 0;
        }
    }

#endif
  for (unsigned i = 0; i < sizeof(pixels); i++)
    {
      pixels[i] = i % 63;
    }

#ifdef CONFIG_GAMES_SEGA_GENESIS_PIPELINE
  fail_at = 2;
  draw(0, 320, 1024, 600, 1);
  fail_at = 0;
  assert(draw(0, 320, 1024, 597, 1) == 1024 * 597);
  puts("PASS DMA overlap, last partial band and abort");
#endif
  for (unsigned width = 256; width <= 320; width += 64)
    {
      for (unsigned p = 0; p < 2; p++)
        {
          assert(draw(p, width, 800, 640, 1) == 752 * 600);
        }

      assert(!draw(0, width, 800, 640, 0));
      pixels[0] ^= 7;
      pixels[223 * 320 + width - 1] ^= 1;
      pixels[2 * 320 + 57] ^= 4; /* Source row straddles two bands. */
      for (unsigned p = 0; p < 2; p++)
        {
          assert(draw(p, width, 800, 640, 0) == 3 * 752 * 8);
        }

      assert(!draw(1, width, 800, 640, 0));
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

      /* Simulate a failed DMA after the first write: no commit. */

      struct genesis_viewport v = genesis_fit(1024, 600, 800, 640);

      assert(genesis_previous(&history, 1, width, v, 0));
      pages[1][140] ^= 11;
      assert(draw(1, width, 800, 640, 0) == 752 * 600);
#endif
      assert(draw(1, 576 - width, 800, 640, 0) == 752 * 600);
      assert(draw(1, width, 1024, 600, 0) == 1024 * 600);
      memset(pixels, 31, sizeof(pixels));
      assert(draw(0, width, 640, 480, 1) == 640 * 480);
      assert(draw(0, width, 640, 480, 1) == 640 * 480);
    }

  puts("PASS alternating pages, H32/H40, sparse writes and invalidation");
}
