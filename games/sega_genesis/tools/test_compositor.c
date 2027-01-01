/****************************************************************************
 * apps/games/sega_genesis/tools/test_compositor.c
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
 * @file test_compositor.c
 * @brief Check cached spans and sprite selection against packed VRAM.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include "genesis_render.c"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct genesis_raster_s raster;
static struct genesis_vdp_s v =
{
  .raster = &raster
};
static uint8_t low[320];
static uint8_t high[320];
static uint8_t dst[322];
static unsigned seed = 123;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static unsigned next_value(void)
{
  seed = 1664525u * seed + 1013904223u;
  return seed >> 8;
}

static unsigned pixel(unsigned entry, unsigned x, unsigned y)
{
  x = (x & 7) ^ (entry & 0x800 ? 7 : 0);
  y = (y & 7) ^ (entry & 0x1000 ? 7 : 0);
  unsigned packed = v.vram[(entry & 2047) * 32 + y * 4 + x / 2];
  unsigned index = x & 1 ? packed & 15 : packed >> 4;

  return index ? index | ((entry >> 9) & 48) : 0;
}

static unsigned plane(unsigned base, unsigned x, unsigned y,
                      unsigned *priority)
{
  unsigned addr = base + 2 * (((y & 255) >> 3) * 64 + ((x & 511) >> 3));
  unsigned entry = v.vram[addr] * 256u + v.vram[addr + 1];

  *priority = entry >> 15;
  return pixel(entry, x, y);
}

static void check(unsigned width, unsigned y, int a, int b, int va, int vb,
                  int sprites)
{
  unsigned nz = 0;
  unsigned sp = 0;
  unsigned expected = 0;
  unsigned covered = 0;

  dst[0] = dst[width + 1] = 0xaa;
  fused_scanline_fullscroll(&v, y, width, 64, 32, a, b, va, vb, low, high,
                            sprites, dst + 1, &nz, &sp);
  for (unsigned x = 0; x < width; x++)
    {
      unsigned pa;
      unsigned pb;
      unsigned ca = plane(0xc000, x - a, y + va, &pa);
      unsigned cb = plane(0xe000, x - b, y + vb, &pb);
      unsigned c = high[x]    ? high[x]
                   : pa && ca ? ca
                   : pb && cb ? cb
                   : low[x]   ? low[x]
                   : ca       ? ca
                   : cb       ? cb
                              : v.line_backdrop[y];

      assert(dst[x + 1] == c);
      expected += c != 0;
      covered += low[x] || high[x];
    }

  assert(dst[0] == 0xaa && dst[width + 1] == 0xaa);
  assert(nz == expected && sp == covered);
}

/**
 * @brief Keep the SAT limit even for clipped sprites, in linked order.
 */

static void check_sprites(unsigned width)
{
  struct sprite_s sprites[80];
  unsigned limit = width == 320 ? 20 : 16;

  for (int i = 0; i < 80; i++)
    {
      sprites[i].y = i < 25 ? -4 : (int)(next_value() % 270) - 25;
      sprites[i].x = i == 0 ? -40 : (int)(next_value() % 380) - 35;
      sprites[i].h = 8 * (1 + next_value() % 4);
      sprites[i].w = 8 * (1 + next_value() % 4);
      sprites[i].attr = next_value();
    }

  /* Raw X zero masks subsequent sprites only after a nonzero X. */

  sprites[0].x = -128;
  sprites[4].x = -128;
  index_sprites(sprites, 80, limit, width);
  for (int y = 0; y < 224; y++)
    {
      unsigned seen = 0;
      unsigned fetched = 0;
      bool armed = false;
      uint8_t expected[2][320] =
      {
        0
      };

      memset(low, 0, sizeof(low));
      memset(high, 0, sizeof(high));
      for (unsigned i = 0; i < 80 && seen < limit; i++)
        {
          const struct sprite_s *s = &sprites[i];
          unsigned dy = y - s->y;

          if (dy >= s->h)
            {
              continue;
            }

          seen++;
          if (s->x == -128 && armed)
            {
              break;
            }

          armed |= s->x != -128;
          unsigned start = fetched;

          fetched += s->w;
          if (s->attr & 0x1000)
            {
              dy = s->h - 1 - dy;
            }

          for (unsigned x = 0; x < width; x++)
            {
              unsigned dx = x - s->x;

              if (dx >= s->w || start + dx >= width)
                {
                  continue;
                }

              if (s->attr & 0x800)
                {
                  dx = s->w - 1 - dx;
                }

              unsigned tile
                  = (s->attr + dx / 8 * (s->h / 8) + dy / 8) & 2047;
              uint8_t *p = &expected[s->attr >> 15][x];

              if (!expected[0][x] && !expected[1][x])
                {
                  *p = pixel(tile | (s->attr & 0x6000), dx, dy);
                }
            }
        }

      sprite_scanline(&v, sprites, g_lines[y].ids, g_lines[y].count, y,
                      width, low, high);
      assert(!memcmp(low, expected[0], sizeof(low)));
      assert(!memcmp(high, expected[1], sizeof(high)));
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  for (unsigned y = 0; y < 224; y++)
    {
      raster.line[y].reg[2] = 0x30;
      raster.line[y].reg[4] = 7;
    }

  tile_cache_begin(&v);
  memset(v.vram + 32, 0x76, 32);
  for (unsigned i = 0; i < 40; ++i)
    {
      v.vram[0xc001 + i * 2] = 1;
      v.vram[0xe001 + i * 2] = 2;
    }

  check(320, 0, 0, 0, 0, 0, 0);
  unsigned cold = g_tile_misses;

  memset(v.vram + 32, 0, 32);
  v.tile_version[1]++;
  check(320, 0, 0, 0, 0, 0, 0);
  for (unsigned i = 0; i < sizeof(v.vram); i++)
    {
      v.vram[i] = next_value();
    }

  v.tile_reset_serial++;
  tile_cache_begin(&v);
  for (unsigned i = 0; i < 2500; i++)
    {
      unsigned addr = next_value() & 65535;

      v.vram[addr] ^= 0x5a;
      v.tile_version[addr >> 5]++;
      v.line_backdrop[i % 224] = next_value() & 63;
      v.reg[7] = v.line_backdrop[i % 224] ^ 63;
      for (unsigned x = 0; x < 320; x++)
        {
          low[x] = i % 3 && next_value() % 9 == 0 ? 5 : 0;
          high[x] = i % 3 && next_value() % 7 == 0 ? 37 : 0;
        }

      check(i & 1 ? 320 : 256, i % 224, (int)(next_value() % 512) - 256,
            next_value() % 512, next_value() % 256, next_value() % 256,
            i % 3);
    }

  check_sprites(256);
  check_sprites(320);
  genesis_cache_release(g_tile_cache);
  if (GENESIS_CACHE_TILES > 2)
    {
      assert(cold
             == 1); /* An opaque front plane must hide the rear fetch. */
    }

  puts(
      "PASS 2500 mixed rows, sprite limits, "
      "priorities, flips, edits and culling");
}
