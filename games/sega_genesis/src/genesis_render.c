/****************************************************************************
 * apps/games/sega_genesis/src/genesis_render.c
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
 * @file genesis_render.c
 * @brief Composite Genesis tiles and sprites into an indexed framebuffer.
 *
 * The compositor reads guest video memory and produces palette indices, not
 * RGB pixels. With DMA2D scanout enabled, the scaler stages bands in SRAM
 * and updates the inactive page before the next LTDC reload. Otherwise
 * the CPU scales each row directly into the framebuffer.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <nuttx/video/fb.h>
#ifdef CONFIG_ARCH_DCACHE
#include <nuttx/cache.h>
#endif
#include "genesis_cache.h"
#include "genesis_profile.h"
#include "genesis_vdp.h"
#include "genesis_render.h"
#include "genesis_scale.h"
#include "genesis_launch.h"
#include "genesis_scan.h"
#if defined(CONFIG_GAMES_SEGA_GENESIS_DMA2D) \
    && defined(CONFIG_GAMES_SEGA_GENESIS_PIPELINE)

/* The inline band uploader calls this board DMA2D helper. */

extern int stm32_dma2d_genesis_pipeline(const void *src, void *dst,
                                 unsigned src_stride, unsigned dst_stride,
                                 unsigned width_bytes, unsigned height,
                                 void (*prepare)(void *), void *arg);

#include "genesis_pipeline.h"
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct genesis_viewport g_output;
static const struct genesis_resolution *applied_mode;
static unsigned clear_pages;
static unsigned g_panel_w;
static unsigned g_panel_h;

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define SRC_H 224u

/* Native scanlines are staged before viewport scaling. */

#define GENESIS_NATIVE_CENTER 1
#define STAGE_STRIDE 320u

#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D

/* Board DMA2D helper; the CPU path requires no private driver API. */

extern int stm32_dma2d_genesis_copy_l8x2(const void *source, void *dest,
                                       unsigned source_stride,
                                       unsigned dest_stride,
                                       unsigned width_bytes,
                                       unsigned height);
#ifdef CONFIG_GAMES_SEGA_GENESIS_AXI_FRAMES
static uint8_t g_axi_frames[3 * STAGE_STRIDE * SRC_H]
  __attribute__((aligned(32)));
#else
static uint8_t *g_dma_reserve;
#endif
static uint8_t *g_dma_lines;
static bool g_dma_enabled;
#endif

/* Immutable zero sprite plane for scanlines without sprite pixels.
 * Avoid clearing 2 * src_w bytes on every sprite-free scanline.
 */

static const uint8_t g_v062_empty_sprite_row[320] =
{
  0
};

/* 0=composite; 1=A; 2=B; 3=priority; 4=A+sprites; 5=B+sprites. */

static unsigned g_view;

/* CRAM changes the colors, not the indices. Keep nibble zero transparent
 * in every palette bank so that lower layers remain visible.
 */

static const uint8_t g_v048c_palette_index[4][16] =
{
  {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
  },
  {
    0, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  },
  {
    0, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47
  },
  {
    0, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63
  }
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void
genesis_render_set_view(unsigned view)
{
  g_view = view <= 5u ? view : 0u;
}

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint16_t
vrword(const struct genesis_vdp_s *v, uint32_t addr)
{
  return ((uint16_t)v->vram[addr & 65535u] << 8)
         | v->vram[(addr + 1u) & 65535u];
}

/* Cache only the configured prefix of VRAM tiles. The remaining tiles
 * use the same direct decoder as a machine without cache memory.
 */

static uint8_t *g_tile_cache;
static bool g_cache_initialized;

static inline bool
tile_cached(unsigned entry)
{
#if GENESIS_CACHE_TILES == 0
  (void)entry;
  return false;
#else
  return g_tile_cache != NULL && (entry & 0x07ffu) < GENESIS_CACHE_TILES;
#endif
}

#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

/* One bit per row. Both masks share the decoded tile's VRAM version. */

#define COVERAGE_COUNT (GENESIS_CACHE_TILES ? GENESIS_CACHE_TILES : 1)
static uint8_t g_empty[COVERAGE_COUNT];
static uint8_t g_opaque[COVERAGE_COUNT];

/**
 * @brief Select the source row before testing coverage, including Y flip.
 */

static inline unsigned row_bit(uint16_t entry, unsigned y)
{
  return 1u << ((y & 7u) ^ ((entry & 0x1000u) ? 7u : 0u));
}
#endif
#ifdef GENESIS_LOCAL

GENESIS_LOCAL
#endif
static uint32_t g_tile_stamp[GENESIS_CACHE_TILES ? GENESIS_CACHE_TILES : 1];
static uint32_t g_cache_reset_serial = UINT32_MAX;
static uint32_t g_tile_hits;
static uint32_t g_tile_misses;

/**
 * @brief Invalidate stale tile data when the VDP starts a new generation.
 */

static void
tile_cache_begin(const struct genesis_vdp_s *v)
{
  if (!g_cache_initialized)
    {
      g_tile_cache = genesis_cache_acquire();
      g_cache_initialized = true;
      printf("Genesis: tile cache %s, %u bytes at %p\n",
             !g_tile_cache ? "off" : GENESIS_CACHE_START ? "fixed" : "heap",
             g_tile_cache ? (unsigned)GENESIS_CACHE_BYTES : 0u,
             (void *)g_tile_cache);
    }
  else if (g_cache_reset_serial == v->tile_reset_serial)
    {
      return;
    }

  memset(g_tile_stamp, 0xff, sizeof(g_tile_stamp));
  g_cache_reset_serial = v->tile_reset_serial;
}

/**
 * @brief Decode and classify only patterns modified since the last fetch.
 */

#ifdef GENESIS_HOT
GENESIS_HOT __attribute__((noinline))
#endif
static void
decode_tile(const struct genesis_vdp_s *v, unsigned tile, uint8_t *out)
{
  const uint8_t *src = v->vram + tile * 32u;
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  unsigned empty = 0;
  unsigned opaque = 0;
#endif
  for (unsigned row = 0; row < 8; row++)
    {
      for (unsigned col = 0; col < 4; col++)
        {
          uint8_t pair = src[row * 4 + col];

          out[row * 8 + col * 2] = pair >> 4;
          out[row * 8 + col * 2 + 1] = pair & 15u;
        }
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

      uint32_t left;
      uint32_t right;

      memcpy(&left, out + row * 8, 4);
      memcpy(&right, out + row * 8 + 4, 4);
      if (!(left | right))
        {
          empty |= 1u << row;
        }

      /* Decoded bytes are 0..15: adding 15 sets bit 4 exactly for
       * nonzero pixels, with no carry between adjacent bytes.
       */

      uint32_t solid = (left + 0x0f0f0f0fu) & (right + 0x0f0f0f0fu);

      if ((solid & 0x10101010u) == 0x10101010u)
        {
          opaque |= 1u << row;
        }
#endif
    }
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

  g_empty[tile] = empty;
  g_opaque[tile] = opaque;
#endif
  g_tile_stamp[tile] = v->tile_version[tile];
  ++g_tile_misses;
}

/**
 * @brief Resolve a row only after checking that the tile fits the cache.
 *
 * Keep the DTCM stamp base local to this small ITCM routine. Inlining into
 * the fused compositor spilled it to a stack slot shared with pointers.
 * The target layout test checks the actual loads after optimization.
 */

#ifdef GENESIS_HOT
GENESIS_HOT __attribute__((noinline, noclone))
#endif
static const uint8_t *
tile_row_cached(const struct genesis_vdp_s *v, uint16_t entry, unsigned y)
{
  unsigned tile = entry & 0x07ffu;
  unsigned py = (y & 7u) ^ ((entry & 0x1000u) ? 7u : 0u);
  uint8_t *out = g_tile_cache + tile * 64u;

  if (g_tile_stamp[tile] != v->tile_version[tile])
    {
      decode_tile(v, tile, out);
    }
  else
    {
      ++g_tile_hits;
    }

  return out + py * 8u;
}

static inline uint8_t
tile_pixel(const struct genesis_vdp_s *v, uint16_t entry, unsigned x,
           unsigned y)
{
  unsigned px = (x & 7u) ^ ((entry & 0x0800u) ? 7u : 0u);
  uint8_t pixel;

  if (tile_cached(entry))
    {
      pixel = tile_row_cached(v, entry, y)[px];
    }
  else
    {
      unsigned py = (y & 7u) ^ ((entry & 0x1000u) ? 7u : 0u);
      unsigned addr = (entry & 0x07ffu) * 32u + py * 4u + (px >> 1);
      uint8_t pair = v->vram[addr];

      pixel = (px & 1u) ? (pair & 15u) : (pair >> 4);
    }

  return pixel ? (uint8_t)((((entry >> 13) & 3u) << 4) | pixel) : 0;
}

static inline uint8_t
tile_row_pixel(const uint8_t *row, uint16_t entry, unsigned x)
{
  unsigned px = x & 7u;

  if (entry & 0x0800u)
    {
      px = 7u - px;
    }

  uint8_t pixel = row[px];

  return pixel ? (uint8_t)((((entry >> 13) & 3u) << 4) | pixel) : 0;
}

static unsigned
plane_size(unsigned bits)
{
  static const unsigned sizes[4] =
  {
    32u, 64u, 128u, 128u
  };

  return sizes[bits & 3u];
}

static int16_t
hscroll(const struct genesis_vdp_s *v, unsigned plane, unsigned y)
{
  return v->raster->line[y].horizontal[plane];
}

/* Mode 5 window: register 3 selects name table, registers 17/18
 * select horizontal/vertical window side and position. Window replaces
 * plane A at selected screen coordinates, not an extra transparent layer.
 * Horizontal position units are 16 pixels, vertical units are 8 pixels.
 */

static inline bool
window_active(const struct genesis_vdp_s *v, unsigned x, unsigned y,
              unsigned h40)
{
  unsigned hx = (v->raster->line[y].reg[17] & 0x1fu) * 16u;
  unsigned vy = (v->raster->line[y].reg[18] & 0x1fu) * 8u;
  bool h = (v->raster->line[y].reg[17] & 0x80u) ? x >= hx : x < hx;
  bool vert = (v->raster->line[y].reg[18] & 0x80u) ? y >= vy : y < vy;

  (void)h40;
  return h || vert;
}

static uint16_t
window_entry(const struct genesis_vdp_s *v, unsigned x, unsigned y,
             unsigned h40)
{
  uint32_t base
      = ((uint32_t)(v->raster->line[y].reg[3] & (h40 ? 0x3cu : 0x3eu))
         << 10) & 65535u;
  unsigned stride = h40 ? 64u : 32u;

  return vrword(v, base + 2u * ((y >> 3) * stride + (x >> 3)));
}

/* With column scrolling disabled, the whole line shares one source Y.
 * Each output word holds a palette index in the low byte and the tile
 * priority in bit 8. A zero index stays transparent at either priority.
 */

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
static void
background_scanline_fullscroll(const struct genesis_vdp_s *v, unsigned plane,
                               unsigned y, unsigned width, unsigned cols,
                               unsigned rows, int hs, int16_t vs,
                               uint16_t *out)
{
  const unsigned xmask = cols * 8u - 1u;
  const unsigned sy = (y + (unsigned)vs) & (rows * 8u - 1u);
  const uint32_t base = plane == 0u
      ? (((uint32_t)(v->raster->line[y].reg[2] & 0x38u) << 10) & 65535u)
      : (((uint32_t)(v->raster->line[y].reg[4] & 7u) << 13) & 65535u);
  const uint32_t rowbase = base + (((sy >> 3) & (rows - 1u)) * cols << 1);
  unsigned x = 0u;

  while (x < width)
    {
      unsigned sx = ((unsigned)((int)x - hs)) & xmask;
      unsigned tx = sx & 7u;
      unsigned n = 8u - tx;

      if (n > width - x)
        {
          n = width - x;
        }

      uint16_t entry = vrword(v, rowbase + (((sx >> 3) & (cols - 1u)) << 1));
      const uint16_t pal = (uint16_t)(((entry >> 13) & 3u) << 4);
      const uint16_t pri = (entry & 0x8000u) ? 0x100u : 0u;

      if (tile_cached(entry))
        {
          const uint8_t *row = tile_row_cached(v, entry, sy);

          if (entry & 0x0800u)
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  uint8_t c = row[7u - tx - k];

                  out[x + k] = pri | (c ? (pal | c) : 0u);
                }
            }
          else
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  uint8_t c = row[tx + k];

                  out[x + k] = pri | (c ? (pal | c) : 0u);
                }
            }
        }
      else
        {
          for (unsigned k = 0; k < n; ++k)
            {
              out[x + k] = pri | tile_pixel(v, entry, sx + k, sy);
            }
        }

      x += n;
    }
}

/* Fused full-scroll background + priority + native L8 generation.
 * One traversal, no 2x320 uint16_t plane scanline buffers and no separate
 * background-to-mixer pass. The slow path is retained for window/column
 * scrolling and diagnostic views. Each plane's tile row is resolved only
 * when its source X crosses a tile boundary.
 */

/**
 * @brief Combine background fetch and priority mixing for full-plane
 *     scrolling.
 */

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
static void
fused_scanline_fullscroll(const struct genesis_vdp_s *v, unsigned y,
                          unsigned width, unsigned cols, unsigned rows,
                          int hs_a, int hs_b, int16_t vs_a, int16_t vs_b,
                          const uint8_t *sprite_lo, const uint8_t *sprite_hi,
                          bool scanline_has_sprites, uint8_t *dst,
                          unsigned *nonzero, unsigned *sprite_pixels)
{
  const unsigned xmask = cols * 8u - 1u;
  const unsigned ymask = rows * 8u - 1u;
  const unsigned ya = (y + (unsigned)vs_a) & ymask;
  const unsigned yb = (y + (unsigned)vs_b) & ymask;
  const uint32_t abase
      = (((uint32_t)(v->raster->line[y].reg[2] & 0x38u) << 10) & 65535u)
        + ((ya >> 3) * cols << 1);
  const uint32_t bbase
      = (((uint32_t)(v->raster->line[y].reg[4] & 7u) << 13) & 65535u)
        + ((yb >> 3) * cols << 1);
  const uint8_t backdrop = v->line_backdrop[y];

  unsigned nz = 0;
  unsigned sp = 0;
  unsigned x = 0;

  while (x < width)
    {
      unsigned xa = ((unsigned)((int)x - hs_a)) & xmask;
      unsigned xb = ((unsigned)((int)x - hs_b)) & xmask;
      unsigned n = 8u - (xa & 7u);
      unsigned nb = 8u - (xb & 7u);

      if (n > nb)
        {
          n = nb;
        }

      if (n > width - x)
        {
          n = width - x;
        }

      uint16_t ae = vrword(v, abase + ((xa >> 3) << 1));
      uint16_t be = vrword(v, bbase + ((xb >> 3) << 1));
      const uint8_t *alut = g_v048c_palette_index[(ae >> 13) & 3u];
      const uint8_t *blut = g_v048c_palette_index[(be >> 13) & 3u];
      const bool apri = (ae & 0x8000u) != 0;
      const bool bpri = (be & 0x8000u) != 0;
      const uint8_t *arow = NULL;
      const uint8_t *brow = NULL;
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

      /* Without sprites an opaque front row wins the entire span. Resolve
       * it first: the rear pattern may not even need to be decoded.
       */

      if (!scanline_has_sprites)
        {
          bool front_b = bpri && !apri;
          uint16_t entry = front_b ? be : ae;
          unsigned sy = front_b ? yb : ya;

          if (tile_cached(entry))
            {
              const uint8_t *row = tile_row_cached(v, entry, sy);

              if (g_opaque[entry & 0x07ffu] & row_bit(entry, sy))
                {
                  unsigned offset = (front_b ? xb : xa) & 7u;
                  unsigned flip = entry & 0x0800u ? 7u : 0u;
                  unsigned bank = (entry >> 9) & 0x30u;

                  for (unsigned k = 0; k < n; k++)
                    {
                      dst[x + k] = bank | row[(offset + k) ^ flip];
                    }

                  nz += n;
                  x += n;
                  continue;
                }

              if (front_b)
                {
                  brow = row;
                }
              else
                {
                  arow = row;
                }
            }
        }
#endif

      if (!arow && tile_cached(ae))
        {
          arow = tile_row_cached(v, ae, ya);
        }

      if (!brow && tile_cached(be))
        {
          brow = tile_row_cached(v, be, yb);
        }

      const unsigned ax = xa & 7u;
      const unsigned bx = xb & 7u;

      /* Make horizontal flip a span-level pointer direction,
       * rather than two conditionals on every pixel.  Priority is also
       * specialized per span; transparent high-priority tiles must still
       * fall through to lower layers.
       */

      const int astep = (ae & 0x0800u) ? -1 : 1;
      const int bstep = (be & 0x0800u) ? -1 : 1;
      const uint8_t *ap
          = arow ? arow + ((ae & 0x0800u) ? 7u - ax : ax) : NULL;
      const uint8_t *bp
          = brow ? brow + ((be & 0x0800u) ? 7u - bx : bx) : NULL;
      const uint8_t *sl = sprite_lo + x;
      const uint8_t *sh = sprite_hi + x;

      /* Native L8 staging is byte-addressed: do not use 16-bit stores. */

      uint8_t *d = dst + x;

      /* Keep the original uncached fallback, including its nibble
       * extraction semantics, for low-memory configurations.
       */

      if (!ap || !bp)
        {
          for (unsigned k = 0; k < n; ++k)
            {
              uint8_t ac = (uint8_t)(tile_pixel(v, ae, xa + k, ya) & 15u);
              uint8_t bc = (uint8_t)(tile_pixel(v, be, xb + k, yb) & 15u);
              uint8_t a = alut[ac];
              uint8_t b = blut[bc];
              uint8_t slo = sl[k];
              uint8_t shi = sh[k];
              uint8_t color = shi           ? shi
                              : (a && apri) ? a
                              : (b && bpri) ? b
                              : slo         ? slo
                              : a           ? a
                              : b           ? b
                                            : backdrop;

              nz += color != 0u;
              sp += slo != 0u || shi != 0u;
              d[k] = color;
            }
        }
      else
        {
          /* Most background spans contain no sprite pixels.
           * Test once per span and avoid sprite loads and priority mixing
           * in the hot loop when both sprite layers are empty.
           */

          unsigned sprite_any = 0u;

          if (scanline_has_sprites)
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  sprite_any |= (unsigned)(sl[k] | sh[k]);
                }
            }

          if (sprite_any == 0u)
            {
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
              if ((g_empty[ae & 0x07ffu] & row_bit(ae, ya))
                  && (g_empty[be & 0x07ffu] & row_bit(be, yb)))
                {
                  memset(d, backdrop, n);
                  nz += backdrop ? n : 0;
                  x += n;
                  continue;
                }
#else

              /* Staged zero-row rejection. The first 32-bit
               * word of each decoded row usually rejects opaque tiles;
               * only then read the remaining words. No false-positive
               * backdrop fill is possible: all 16 bytes must be zero.
               * memcpy avoids alignment assumptions on decoded rows.
               */

              uint32_t az0;
              uint32_t bz0;

              memcpy(&az0, arow, sizeof(az0));
              memcpy(&bz0, brow, sizeof(bz0));
              if ((az0 | bz0) == 0u)
                {
                  uint32_t az1;
                  uint32_t bz1;

                  memcpy(&az1, arow + 4, sizeof(az1));
                  memcpy(&bz1, brow + 4, sizeof(bz1));
                  if ((az1 | bz1) == 0u)
                    {
                      memset(d, backdrop, n);
                      if (backdrop != 0u)
                        {
                          nz += n;
                        }

                      x += n;
                      continue;
                    }
                }
#endif

              /* Integrated forward-only four-pixel packed compositor.
               * A zero byte in the front word selects the rear byte.
               * A nonzero byte selects the front byte. The zero-byte
               * detection runs in parallel on four decoded pixels.
               * Use memcpy for alignment/strict-aliasing safety.
               * Keep the original per-pixel compositor for hflip or
               * short tails. Palette indices are applied AFTER selecting
               * the winning plane, retaining per-plane palette banks.
               */

              if (astep == 1 && bstep == 1 && n >= 4u)
                {
                  const bool bfront = bpri && !apri;
                  const uint8_t *front = bfront ? bp : ap;
                  const uint8_t *rear = bfront ? ap : bp;
                  const uint8_t *flut = bfront ? blut : alut;
                  const uint8_t *rlut = bfront ? alut : blut;
                  unsigned k = 0u;

                  for (; k + 4u <= n; k += 4u)
                    {
                      uint32_t fw;
                      uint32_t rw;

                      memcpy(&fw, front + k, sizeof(fw));
                      memcpy(&rw, rear + k, sizeof(rw));

                      /* Each byte is a decoded 0..15 pixel.  Construct
                       * four independent 0xFF/0x00 select masks without
                       * relying on the borrow-sensitive zero-byte trick.
                       */

                      uint32_t fm = 0u;

                      fm |= (uint32_t) - (int32_t)((fw & 0x000000ffu) != 0u)
                            & 0x000000ffu;
                      fm |= (uint32_t) - (int32_t)((fw & 0x0000ff00u) != 0u)
                            & 0x0000ff00u;
                      fm |= (uint32_t) - (int32_t)((fw & 0x00ff0000u) != 0u)
                            & 0x00ff0000u;
                      fm |= (uint32_t) - (int32_t)((fw & 0xff000000u) != 0u)
                            & 0xff000000u;
                      uint32_t selected = (fw & fm) | (rw & ~fm);

                      /* Palette choice remains per pixel because each
                       * plane has its own CRAM palette selection.
                       */

                      for (unsigned j = 0; j < 4u; ++j)
                        {
                          unsigned shift = j * 8u;
                          uint8_t pix = (uint8_t)(selected >> shift);
                          uint8_t color = (fm & (0xffu << shift))
                                              ? flut[pix]
                                              : (pix ? rlut[pix] : backdrop);

                          d[k + j] = color;
                          nz += color != 0u;
                        }
                    }

                  /* Scalar tail: same plane order and transparency. */

                  for (; k < n; ++k)
                    {
                      uint8_t fc = front[k];
                      uint8_t rc = rear[k];
                      uint8_t color
                          = fc ? flut[fc] : rc ? rlut[rc] : backdrop;
                      d[k] = color;
                      nz += color != 0u;
                    }

                  x += n;
                  continue;
                }

              /* Process four pixels per iteration, retaining the
               * exact demand-driven rear-plane reads and priority ordering.
               * The tail handles spans of length 1..3.
               */

              unsigned k = 0u;
#define GENESIS_V053_B_FRONT_PIXEL()                                          \
  do                                                                           \
    {                                                                          \
      uint8_t bc = *bp;                                                        \
      uint8_t color;                                                           \
      if (bc != 0u)                                                            \
        color = blut[bc];                                                      \
      else                                                                     \
        {                                                                      \
          uint8_t ac = *ap;                                                    \
          color = ac ? alut[ac] : backdrop;                                    \
        }                                                                      \
      d[k++] = color;                                                          \
      nz += color != 0u;                                                       \
      ap += astep;                                                             \
      bp += bstep;                                                             \
    }                                                                          \
  while (0)
#define GENESIS_V053_A_FRONT_PIXEL()                                          \
  do                                                                           \
    {                                                                          \
      uint8_t ac = *ap;                                                        \
      uint8_t color;                                                           \
      if (ac != 0u)                                                            \
        color = alut[ac];                                                      \
      else                                                                     \
        {                                                                      \
          uint8_t bc = *bp;                                                    \
          color = bc ? blut[bc] : backdrop;                                    \
        }                                                                      \
      d[k++] = color;                                                          \
      nz += color != 0u;                                                       \
      ap += astep;                                                             \
      bp += bstep;                                                             \
    }                                                                          \
  while (0)
              if (bpri && !apri)
                {
                  for (; k + 4u <= n; )
                    {
                      GENESIS_V053_B_FRONT_PIXEL();
                      GENESIS_V053_B_FRONT_PIXEL();
                      GENESIS_V053_B_FRONT_PIXEL();
                      GENESIS_V053_B_FRONT_PIXEL();
                    }
                  while (k < n)
                    {
                      GENESIS_V053_B_FRONT_PIXEL();
                    }
                }
              else
                {
                  for (; k + 4u <= n; )
                    {
                      GENESIS_V053_A_FRONT_PIXEL();
                      GENESIS_V053_A_FRONT_PIXEL();
                      GENESIS_V053_A_FRONT_PIXEL();
                      GENESIS_V053_A_FRONT_PIXEL();
                    }
                  while (k < n)
                    {
                      GENESIS_V053_A_FRONT_PIXEL();
                    }
                }
#undef GENESIS_V053_A_FRONT_PIXEL
#undef GENESIS_V053_B_FRONT_PIXEL

              x += n;
              continue;
            }

          /* Choose the plane order once for all pixels in the span. */

#define GENESIS_FUSED_SPAN(PRIORITY_EXPR)                                     \
  do                                                                           \
    {                                                                          \
      for (unsigned k = 0; k < n; ++k)                                         \
        {                                                                      \
          uint8_t ac = *ap, bc = *bp;                                          \
          uint8_t a = alut[ac];                                                \
          uint8_t b = blut[bc];                                                \
          uint8_t slo = sl[k], shi = sh[k];                                    \
          uint8_t color = shi ? shi : (PRIORITY_EXPR);                         \
          nz += color != 0u;                                                   \
          sp += (slo | shi) != 0u;                                             \
          d[k] = color;                                                        \
          ap += astep;                                                         \
          bp += bstep;                                                         \
        }                                                                      \
    }                                                                          \
  while (0)
          switch (((unsigned)apri << 1) | (unsigned)bpri)
            {
              case 0u:
                GENESIS_FUSED_SPAN(slo ? slo : a ? a : b ? b : backdrop);
                break;
              case 1u:
                GENESIS_FUSED_SPAN(b ? b : slo ? slo : a ? a : backdrop);
                break;
              case 2u:
                GENESIS_FUSED_SPAN(a ? a : slo ? slo : b ? b : backdrop);
                break;
              default:
                GENESIS_FUSED_SPAN(a ? a : b ? b : slo ? slo : backdrop);
                break;
            }
#undef GENESIS_FUSED_SPAN
        }

      x += n;
    }

  *nonzero += nz;
  *sprite_pixels += sp;
}

/* Column scroll changes at 16-pixel screen boundaries. Horizontal scroll
 * can shift a tile edge away from those boundaries, so stop at whichever
 * comes first and fetch the next span with the appropriate scroll value.
 */

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
static void
background_scanline(const struct genesis_vdp_s *v, unsigned plane,
                    unsigned y,
                    unsigned width, unsigned cols, unsigned rows, int hs,
                    const uint16_t *scroll, uint16_t *out)
{
  const unsigned xmask = cols * 8u - 1u;
  const unsigned ymask = rows * 8u - 1u;
  const uint32_t table_base
      = plane == 0u
      ? (((uint32_t)(v->raster->line[y].reg[2] & 0x38u) << 10) & 65535u)
      : (((uint32_t)(v->raster->line[y].reg[4] & 7u) << 13) & 65535u);
  unsigned x = 0;

  while (x < width)
    {
      unsigned sx = ((unsigned)((int)x - hs)) & xmask;
      unsigned sy = (y + (scroll[(x >> 4) * 2 + plane] & 0x3ffu)) & ymask;
      unsigned n = 8u - (sx & 7u);
      unsigned remaining = 16u - (x & 15u);

      if (n > remaining)
        {
          n = remaining;
        }

      if (n > width - x)
        {
          n = width - x;
        }

      uint32_t offset
          = (((sy >> 3) & (rows - 1u)) * cols
             + ((sx >> 3) & (cols - 1u))) << 1;
      uint16_t entry = vrword(v, table_base + offset);
      const uint16_t pal = (uint16_t)(((entry >> 13) & 3u) << 4);
      const uint16_t pri = (entry & 0x8000u) ? 0x0100u : 0u;

      if (tile_cached(entry))
        {
          const uint8_t *row = tile_row_cached(v, entry, sy);
          unsigned tx = sx & 7u;

          if (entry & 0x0800u)
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  uint8_t c = row[7u - tx - k];

                  out[x + k] = pri | (c ? (pal | c) : 0u);
                }
            }
          else
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  uint8_t c = row[tx + k];

                  out[x + k] = pri | (c ? (pal | c) : 0u);
                }
            }
        }
      else
        {
          for (unsigned k = 0; k < n; ++k)
            {
              out[x + k] = pri | tile_pixel(v, entry, sx + k, sy);
            }
        }

      x += n;
    }
}

static void
window_scanline(const struct genesis_vdp_s *v, unsigned y, unsigned x0,
                unsigned x1, unsigned h40, uint16_t *out)
{
  unsigned x = x0;

  while (x < x1)
    {
      unsigned n = 8u - (x & 7u);

      if (n > x1 - x)
        {
          n = x1 - x;
        }

      uint16_t entry = window_entry(v, x, y, h40);
      const uint16_t pal = (uint16_t)(((entry >> 13) & 3u) << 4);
      const uint16_t pri = (entry & 0x8000u) ? 0x0100u : 0u;

      if (tile_cached(entry))
        {
          const uint8_t *row = tile_row_cached(v, entry, y);
          unsigned tx = x & 7u;

          if (entry & 0x0800u)
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  uint8_t c = row[7u - tx - k];

                  out[x + k] = pri | (c ? (pal | c) : 0u);
                }
            }
          else
            {
              for (unsigned k = 0; k < n; ++k)
                {
                  uint8_t c = row[tx + k];

                  out[x + k] = pri | (c ? (pal | c) : 0u);
                }
            }
        }
      else
        {
          for (unsigned k = 0; k < n; ++k)
            {
              out[x + k] = pri | tile_pixel(v, entry, x + k, y);
            }
        }

      x += n;
    }
}

struct sprite_s
{
  int x;
  int y;
  unsigned w;
  unsigned h;
  uint16_t attr;
};

#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

/* One list per visible line, not a second copy of the sprite table. */

struct sprite_line
{
  uint8_t count;
  uint8_t ids[20];
};

static struct sprite_line g_lines[SRC_H];

/**
 * @brief Bin each sprite once to avoid scanning the full list per row.
 * Clipped sprites consume their hardware slot but need no pattern decoding.
 */

static void
index_sprites(const struct sprite_s *sprites, unsigned n, unsigned limit,
              unsigned width)
{
  (void)width;
  for (unsigned y = 0; y < SRC_H; y++)
    {
      g_lines[y].count = 0;
    }

  for (unsigned i = 0; i < n; i++)
    {
      const struct sprite_s *s = &sprites[i];
      int bottom = s->y + (int)s->h;

      if (bottom > (int)SRC_H)
        {
          bottom = SRC_H;
        }

      for (int y = s->y < 0 ? 0 : s->y; y < bottom; y++)
        {
          if (g_lines[y].count >= limit)
            {
              continue;
            }

          struct sprite_line *line = &g_lines[y];

          line->ids[line->count++] = i;
        }
    }
}
#endif

/**
 * @brief Follow the guest sprite link chain in hardware priority order.
 */

static unsigned
read_sprites(const struct genesis_vdp_s *v, struct sprite_s *sprites,
             unsigned limit, unsigned h40, unsigned table)
{
  uint32_t base = ((uint32_t)(table & (h40 ? 0x7eu : 0x7fu)) << 9) & 65535u;
  unsigned index = 0;
  unsigned count = 0;
  bool seen[80] =
  {
    false
  };

  while (count < limit && index < limit && !seen[index])
    {
      uint32_t a = base + index * 8u;
      uint16_t yw = vrword(v, a);
      uint16_t sl = vrword(v, a + 2u);
      struct sprite_s *s = &sprites[count++];

      s->y = (int)(yw & 0x1ffu) - 128;
      s->x = (int)(vrword(v, a + 6u) & 0x1ffu) - 128;
      s->w = (((sl >> 10) & 3u) + 1u) * 8u;
      s->h = (((sl >> 8) & 3u) + 1u) * 8u;
      s->attr = vrword(v, a + 4u);
      seen[index] = true;
      index = sl & 0x7fu;
      if (index == 0u)
        {
          break;
        }
    }

  return count;
}

static inline uint8_t
sprite_pixel(const struct genesis_vdp_s *v, const struct sprite_s *s,
             unsigned x,
             unsigned y)
{
  if ((int)x < s->x || (int)y < s->y || x >= (unsigned)(s->x + (int)s->w)
      || y >= (unsigned)(s->y + (int)s->h))
    {
      return 0;
    }

  unsigned dx = (unsigned)((int)x - s->x);
  unsigned dy = (unsigned)((int)y - s->y);

  if (s->attr & 0x0800u)
    {
      dx = s->w - 1u - dx;
    }

  if (s->attr & 0x1000u)
    {
      dy = s->h - 1u - dy;
    }

  /* Genesis sprite patterns are arranged column-major. */

  unsigned tile
      = ((s->attr & 0x07ffu) + (dx >> 3) * (s->h >> 3) + (dy >> 3))
        & 0x07ffu;
  uint16_t entry = (uint16_t)((s->attr & 0x6000u) | tile);

  return tile_pixel(v, entry, dx, dy);
}

/* Keep the framebuffer open between frames of the same session. */

static int g_fd = -1;
static struct fb_planeinfo_s g_pi;

/**
 * @brief Clear obsolete borders only after a page becomes the back buffer.
 */

static void
clear_resized_page(uint8_t *page, unsigned bit)
{
  if (!(clear_pages & bit))
    {
      return;
    }

  clear_pages &= ~bit;
  if (g_output.w == g_panel_w && g_output.h == g_panel_h)
    {
      return;
    }

  for (unsigned y = 0; y < g_panel_h; y++)
    {
      memset(page + y * g_pi.stride, 0, g_panel_w);
    }
#ifdef CONFIG_ARCH_DCACHE

  up_clean_dcache((uintptr_t)page,
                  (uintptr_t)page + g_panel_h * g_pi.stride);
#endif
}

static unsigned g_last_w;
static unsigned g_render_calls;
static unsigned g_render_attempts;
static uint64_t g_compose_us;
static uint64_t g_transfer_us;

/* Measured stage totals, microseconds. */

static uint64_t g_v18_setup_us;
static uint64_t g_v18_sprite_us;
static uint64_t g_v18_bg_us;
static uint64_t g_v18_window_us;
static uint64_t g_v18_mix_us;
static uint64_t g_v18_dma_cache_us;
static uint64_t g_v18_dma_copy_us;

static uint32_t g_dma_ok;
static uint32_t g_dma_fail;
static uint32_t g_cpu_fallback;
static uint32_t g_dma_max_us;

static uint64_t
timestamp_us(void)
{
  struct timeval t;

  gettimeofday(&t, NULL);
  return (uint64_t)t.tv_sec * 1000000ull + (uint64_t)t.tv_usec;
}

void
genesis_render_print_perf(void)
{
  printf("GENESIS V20 STAGES: renders=%lu setup_ms=%llu sprites_ms=%llu "
         "background_ms=%llu window_ms=%llu mix_scale_ms=%llu "
         "dma_cache_ms=%llu dma_copy_ms=%llu\n",
         (unsigned long)g_render_calls,
         (unsigned long long)(g_v18_setup_us / 1000ull),
         (unsigned long long)(g_v18_sprite_us / 1000ull),
         (unsigned long long)(g_v18_bg_us / 1000ull),
         (unsigned long long)(g_v18_window_us / 1000ull),
         (unsigned long long)(g_v18_mix_us / 1000ull),
         (unsigned long long)(g_v18_dma_cache_us / 1000ull),
         (unsigned long long)(g_v18_dma_copy_us / 1000ull));
  printf(
      "GENESIS V20 AVG_US: setup=%llu sprites=%llu background=%llu "
      "window=%llu mix_scale=%llu dma_cache=%llu dma_copy=%llu\n",
      (unsigned long long)(g_render_calls ? g_v18_setup_us / g_render_calls
                                          : 0),
      (unsigned long long)(g_render_calls ? g_v18_sprite_us / g_render_calls
                                          : 0),
      (unsigned long long)(g_render_calls ? g_v18_bg_us
                          / g_render_calls : 0),
      (unsigned long long)(g_render_calls ? g_v18_window_us / g_render_calls
                                          : 0),
      (unsigned long long)(g_render_calls ? g_v18_mix_us
                          / g_render_calls : 0),
      (unsigned long long)(g_render_calls ? g_v18_dma_cache_us
                          / g_render_calls
                                          : 0),
      (unsigned long long)(g_render_calls ? g_v18_dma_copy_us
                          / g_render_calls
                                          : 0));

  printf(
      "GENESIS V0.30 TILE_CACHE: hits=%lu misses=%lu hit_pct=%lu "
      "reset_serial=%lu\n",
      (unsigned long)g_tile_hits, (unsigned long)g_tile_misses,
      (unsigned long)((g_tile_hits + g_tile_misses) ? (
                          100ull * g_tile_hits
                          / (g_tile_hits + g_tile_misses))
                                                    : 0),
      (unsigned long)g_cache_reset_serial);
  printf(
      "GENESIS V9.6 VIDEO PERF: renders=%lu compose_ms=%llu "
      "dma_ms=%llu dma_max_us=%lu dma_ok=%lu dma_fail=%lu "
      "cpu_fallback=%lu avg_compose_us=%llu avg_dma_us=%llu "
      "tile_misses=%lu tile_cache=%u\n",
      (unsigned long)g_render_calls,
      (unsigned long long)(g_compose_us / 1000ull),
      (unsigned long long)(g_transfer_us / 1000ull),
      (unsigned long)g_dma_max_us, (unsigned long)g_dma_ok,
      (unsigned long)g_dma_fail, (unsigned long)g_cpu_fallback,
      (unsigned long long)(g_render_calls ? g_compose_us
                          / g_render_calls : 0),
      (unsigned long long)(g_dma_ok ? g_transfer_us / g_dma_ok : 0),
      (unsigned long)g_tile_misses, (unsigned)(g_tile_cache != NULL));
}

/* Track which surface LTDC scans and which is available for drawing. */

static uint8_t *g_v048_fb[2];
static uint8_t *g_v048_draw_fb;
static unsigned g_v048_back = 1u;
static bool g_v048_double;
#ifdef CONFIG_STM32_LTDC_FB_DOUBLE_BUFFER
static bool g_v048_reported;

/* Defer synchronization until just before the old front buffer
 * is reused. The current NuttX WAITFORVSYNC ioctl itself initiates a
 * fresh VBlank reload; this is a diagnostic scheduling experiment.
 */

static bool g_v048_pan_pending;
#endif

static uint64_t g_v048_pan_us;
static uint64_t g_v048_wait_us;
static uint64_t g_v048_wait_max_us;
static unsigned g_v048_wait_count;
static unsigned g_v048_pan_count;

static uint16_t g_last_cram[256];
static unsigned g_last_count;
static bool g_palette_valid;
static uint8_t g_red[256];
static uint8_t g_green[256];
static uint8_t g_blue[256];

/**
 * @brief Publish the prepared RGB values only after their page is active.
 */

static int
palette_publish(const struct genesis_raster_s *frame)
{
  struct fb_cmap_s cmap;

  memset(&cmap, 0, sizeof(cmap));
  cmap.first = 0;
  cmap.len = frame->used;
  cmap.red = g_red;
  cmap.green = g_green;
  cmap.blue = g_blue;
  if (ioctl(g_fd, FBIOPUT_CMAP, (unsigned long)(uintptr_t)&cmap) < 0)
    {
      printf("GENESIS V9.1: palette ioctl errno=%d\n", errno);
      return -1;
    }

  memcpy(g_last_cram, frame->colors, frame->used * sizeof(uint16_t));
  g_last_count = frame->used;
  g_palette_valid = true;
  return 0;
}

#if defined(CONFIG_ARCH_CHIP_STM32H743XI) && defined(CONFIG_STM32_LTDC)        \
    && defined(CONFIG_GAMES_SEGA_GENESIS_DMA2D)
#define GENESIS_SCANOUT_GUARD 1
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
static struct genesis_history g_history;
static unsigned g_bands_sent;
static unsigned g_bands_reused;
#endif
#ifndef GENESIS_LCD
#define GENESIS_LCD(off) (*(volatile uint32_t *)(0x50001000u + (off)))
#define GENESIS_BARRIER() __asm__ volatile("dsb sy" ::: "memory")
#endif

/* On the H743 use the original L8 surface plus a private SDRAM page.
 * Limit outstanding FMC reads while scanning the full layer.
 */

#define GENESIS_FMC_ISS (*(volatile uint32_t *)0x51006008u)
static uint32_t *spare;
static bool restore_pending;
static uint32_t old_issue;
static uint32_t original_page;
static unsigned flips;
static unsigned stalls;
static unsigned g_fifo_windows;

/* The H743 error IRQ is not serviced by the normal reload handler.
 * Count affected presentation intervals, not individual missed fetches.
 * Acknowledge only FIFO underrun; leave reload and line flags alone.
 */

#define GENESIS_FIFO_UNDERRUN (1u << 1)

/**
 * @brief Reserve the second L8 page and validate LTDC geometry before
 *     flipping.
 */

static int
full_begin(void)
{
  if (spare)
    {
      return restore_pending ? -ETIMEDOUT : 0;
    }

  if (g_output.pitch > 1024
      || (g_output.x & ~1u) + g_output.pitch > g_panel_w
      || (g_panel_w & 1u) || ((uintptr_t)g_pi.fbmem & 1u) || g_panel_w > 4095
      || g_panel_h > 2047 || g_v048_double || !g_dma_enabled
      || (GENESIS_LCD(0x94) & 7) != 5
      || GENESIS_LCD(0xac) != (uintptr_t)g_pi.fbmem
      || g_pi.stride != g_panel_w
      || GENESIS_LCD(0xb0) != ((g_panel_w << 16) | (g_panel_w + 3u))
      || GENESIS_LCD(0xb4) != g_panel_h)
    {
      return -ENODEV;
    }

  spare = memalign(1024, g_panel_w * g_panel_h);
  if (!spare || (uintptr_t)spare < 0xc0000000u
      || (uintptr_t)spare > 0xc2000000u - g_panel_w * g_panel_h)
    {
      free(spare);
      spare = NULL;
      return -ENOMEM;
    }

  /* DMA fills only the viewport. Keep margins black on both pages. */

  if (g_panel_w != g_output.w || g_panel_h != g_output.h)
    {
      memset(spare, 0, g_panel_w * g_panel_h);
#ifdef CONFIG_ARCH_DCACHE
      up_clean_dcache((uintptr_t)spare,
                      (uintptr_t)spare + g_panel_w * g_panel_h);
#endif
    }

  original_page = GENESIS_LCD(0xac);
  g_fifo_windows = 0;
  GENESIS_LCD(0x3c) = GENESIS_FIFO_UNDERRUN;
  old_issue = GENESIS_FMC_ISS;
  GENESIS_FMC_ISS = old_issue | 1u;
  GENESIS_BARRIER();
  printf("LTDC %ux%u pages=%p,%p\n", g_output.w, g_output.h, g_pi.fbmem,
         (void *)spare);
  return 0;
}

/**
 * @brief Bound the wait for the display controller to latch a page change.
 */

static int
wait_reload(void)
{
  for (unsigned i = 0; i < 40 && (GENESIS_LCD(0x24) & 3); i++)
    {
      usleep(1000);
    }

  return (GENESIS_LCD(0x24) & 3) ? -ETIMEDOUT : 0;
}

/**
 * @brief Restore the original scanout page before releasing SDRAM.
 * @warning Never free a page while the controller may still scan it.
 */

static void
full_end(void)
{
  if (!spare)
    {
      return;
    }

  int rc = wait_reload();

  if (!rc)
    {
      GENESIS_LCD(0xac) = original_page;
      GENESIS_LCD(0x24) = 2;
      rc = wait_reload();
    }

  if (!restore_pending)
    {
      GENESIS_FMC_ISS = old_issue;
    }

  restore_pending = rc != 0;
  if (!rc)
    {
      free(spare);
      spare = NULL;
    }
  else
    {
      printf("LTDC restore timeout: holding scanout page\n");
    }
}

/**
 * @brief Scale the frame into the inactive page and request a vertical blank
 *     reload.
 */

static int
full_show(unsigned width, void (*ready)(void *), void *arg,
          const struct genesis_raster_s *palette)
{
  genesis_phase(GP_OUTPUT);
  if (GENESIS_LCD(0x38) & GENESIS_FIFO_UNDERRUN)
    {
      GENESIS_LCD(0x3c) = GENESIS_FIFO_UNDERRUN;
      ++g_fifo_windows;
    }

  if (GENESIS_LCD(0x24) & 3)
    {
      ++stalls;
    }

  if (wait_reload() < 0)
    {
      return -ETIMEDOUT;
    }

  uint32_t *dst
      = GENESIS_LCD(0xac) == original_page ? spare : (uint32_t *)g_pi.fbmem;
#ifndef CONFIG_GAMES_SEGA_GENESIS_PIPELINE
  static uint32_t band[8 * 1024 / 4] __attribute__((aligned(32)));
#endif
  unsigned page = dst == spare ? 1u : 0u;
  const struct genesis_viewport v = g_output;
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  const uint8_t *old = genesis_previous(&g_history, page, width, v,
                                        clear_pages & (1u << page));
#endif
  clear_resized_page((uint8_t *)dst, 1u << page);
  uint8_t *view = (uint8_t *)dst + v.y * g_panel_w + (v.x & ~1u);
#ifdef CONFIG_GAMES_SEGA_GENESIS_PIPELINE
  struct genesis_pipe pipe =
    {
      .src = g_dma_lines, .old = old, .width = width, .v = v
    };

  if (genesis_pipeline(&pipe, view, g_panel_w) < 0)
    {
      return -EIO;
    }

  g_bands_sent += pipe.sent;
  g_bands_reused += pipe.reused;
#else
  for (unsigned y = 0; y < v.h; y += 8)
    {
      unsigned rows = genesis_band_rows(y, v.h);
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
      if (genesis_band_equal(g_dma_lines, old, width, y, rows, v.h))
        {
          ++g_bands_reused;
          continue;
        }

      ++g_bands_sent;
#endif
      genesis_band(band, g_dma_lines, width, y, rows, v);
#if defined(CONFIG_ARCH_DCACHE) \
    && !defined(CONFIG_ARCH_DCACHE_WRITETHROUGH)
      up_clean_dcache((uintptr_t)band, (uintptr_t)band + sizeof(band));
#endif
      GENESIS_BARRIER();
      if (stm32_dma2d_genesis_copy_l8x2(band, view + y * g_panel_w, v.pitch,
                                      g_panel_w, v.pitch, rows)
          < 0)
        {
          return -EIO;
        }
    }
#endif
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER

  g_dma_lines = genesis_commit_page(&g_history, page, g_dma_lines, width, v);
#endif
  ready(arg);
  GENESIS_LCD(0xac) = (uintptr_t)dst;
  GENESIS_LCD(0x24) = 2; /* next vertical blank */
  ++flips;
  if (!palette)
    {
      return 0;
    }

  /* The H743 CLUT is not shadowed. FBIOPUT_CMAP also triggers immediate
   * reloads, so do not call it while the old page is still active. Poll
   * this flip without a millisecond sleep to publish during blanking.
   */

  uint64_t start = timestamp_us();

  while (GENESIS_LCD(0x24) & 3)
    {
      if (timestamp_us() - start >= 40000u)
        {
          return -ETIMEDOUT;
        }
    }

  return palette_publish(palette);
}
#endif

/* NuttX closes task descriptors at exit but retains app globals. */

void
genesis_render_close(void)
{
  genesis_cache_release(g_tile_cache);
  g_tile_cache = NULL;
  g_cache_initialized = false;
#ifdef GENESIS_SCANOUT_GUARD
  full_end();
#endif
  if (g_fd >= 0)
    {
      close(g_fd);
    }

  g_fd = -1;
  g_palette_valid = false;
  g_view = 0;
#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D
#ifndef CONFIG_GAMES_SEGA_GENESIS_AXI_FRAMES
  free(g_dma_reserve);
  g_dma_reserve = NULL;
#endif
  g_dma_lines = NULL;
  g_dma_enabled = false;
#endif
}

/**
 * @brief Open the framebuffer lazily and validate the memory layout.
 */

static int
framebuffer_init(const char *device)
{
  struct fb_videoinfo_s vi;

  if (g_fd >= 0)
    {
      return 0;
    }
#ifdef GENESIS_SCANOUT_GUARD

  /* Retry a previous launch's restore before touching either page. */

  if (restore_pending)
    {
      full_end();
      if (restore_pending)
        {
          return -ETIMEDOUT;
        }
    }
#endif

  g_fd = open(device, O_RDWR);
  if (g_fd < 0)
    {
      goto fail;
    }

  if (ioctl(g_fd, FBIOGET_VIDEOINFO, (unsigned long)(uintptr_t)&vi) < 0
      || ioctl(g_fd, FBIOGET_PLANEINFO, (unsigned long)(uintptr_t)&g_pi) < 0
      || !vi.xres || !vi.yres || g_pi.bpp != 8 || g_pi.stride < vi.xres
      || g_pi.fblen / g_pi.stride < vi.yres || !g_pi.fbmem)
    {
      goto fail;
    }

  g_panel_w = vi.xres;
  g_panel_h = vi.yres;
  applied_mode = genesis_resolution;
  clear_pages = 0;
  g_output = genesis_fit(g_panel_w, g_panel_h,
                         applied_mode->w, applied_mode->h);
  if (!g_output.w || !g_output.h)
    {
      goto fail;
    }
#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D

#ifdef CONFIG_GAMES_SEGA_GENESIS_AXI_FRAMES
  /* Keep composition, comparison and scaling off the external bus.
   * Only the two LCD scanout pages need SDRAM bandwidth.
   */

  g_dma_lines = g_axi_frames;
  genesis_history_init(&g_history, g_dma_lines, STAGE_STRIDE * SRC_H);
  g_bands_sent = 0;
  g_bands_reused = 0;
  g_dma_enabled = true;
  printf("Genesis: AXI frame storage %p (%lu bytes)\n",
         g_dma_lines, (unsigned long)sizeof(g_axi_frames));
#else
  /* Use a large allocation to prefer SDRAM for DMA staging. Validate
   * the entire buffer before use; otherwise fall back to CPU rendering.
   */

  {
#if defined(GENESIS_SCANOUT_GUARD) \
    && defined(CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER)
    const size_t staging_bytes = 3 * STAGE_STRIDE * SRC_H;
#else
    const size_t staging_bytes = STAGE_STRIDE * SRC_H;
#endif
    const size_t reserve_bytes = 512u * 1024u;
    const uintptr_t sdram_base = 0xc0000000u;
    const uintptr_t sdram_end = 0xc2000000u;
    uintptr_t addr;

    g_dma_lines = (uint8_t *)memalign(32, reserve_bytes);
    addr = (uintptr_t)g_dma_lines;
    if (g_dma_lines && addr >= sdram_base && addr < sdram_end
        && reserve_bytes <= sdram_end - addr
        && staging_bytes <= sdram_end - addr)
      {
        g_dma_reserve = g_dma_lines;
#if defined(GENESIS_SCANOUT_GUARD) \
    && defined(CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER)
        static_assert(3 * STAGE_STRIDE * SRC_H <= 512u * 1024u,
                       "Native frame history exceeds DMA reservation");
        genesis_history_init(&g_history, g_dma_reserve,
                             STAGE_STRIDE * SRC_H);
        g_bands_sent = 0;
        g_bands_reused = 0;
#endif
        g_dma_enabled = true;
        printf("GENESIS V0.38.6 STAGING_ALLOC: region=SDRAM ptr=%p "
               "used_bytes=%lu reserved_bytes=%lu end=%p status=OK\n",
               g_dma_lines, (unsigned long)staging_bytes,
               (unsigned long)reserve_bytes, (void *)(addr + staging_bytes));
      }
    else
      {
        printf("GENESIS V0.38.6 STAGING_ALLOC: ptr=%p "
               "used_bytes=%lu status=REJECTED CPU_FALLBACK\n",
               g_dma_lines, (unsigned long)staging_bytes);
        free(g_dma_lines);
        g_dma_lines = NULL;
        g_dma_enabled = false;
      }
  }
#endif
#endif

  g_v048_fb[0] = (uint8_t *)g_pi.fbmem;
  g_v048_fb[1] = NULL;
  g_v048_draw_fb = g_v048_fb[0];
#ifdef CONFIG_STM32_LTDC_FB_DOUBLE_BUFFER

  /* The driver reserves two consecutive L8 scanout surfaces. Never assume
   * that the second surface exists when fblen reports only one frame.
   */

  if (g_pi.stride <= SIZE_MAX / g_panel_h / 2u
      && g_pi.fblen >= (size_t)g_pi.stride * g_panel_h * 2u)
    {
      g_v048_fb[1] = g_v048_fb[0] + g_pi.stride * g_panel_h;

      /* V0.48c.1: disable unsafe pan path; preserve known-good DMA2D. */

      g_v048_double = false;
    }
  else
    {
      printf("GENESIS V0.48a: double buffer unavailable fblen=%lu\n",
             (unsigned long)g_pi.fblen);
    }
#endif

  printf("GENESIS V0.48c.1 SAFE DISPLAY: double=%u front=%p "
         "back=%p stride=%lu\n",
         (unsigned)g_v048_double, g_v048_fb[0], g_v048_fb[1],
         (unsigned long)g_pi.stride);
  printf("GENESIS V9.8.2: framebuffer ready fd=%d fb=%p stride=%lu DMA=%u\n",
         g_fd, g_pi.fbmem, (unsigned long)g_pi.stride,
#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D
         (unsigned)g_dma_enabled
#else
         0u
#endif
  );

  /* Clear the margins once. Each frame overwrites the active area. */

  for (unsigned y = 0; y < g_panel_h; ++y)
    {
      memset((uint8_t *)g_pi.fbmem + y * g_pi.stride, 0, g_panel_w);
    }
#ifdef CONFIG_ARCH_DCACHE

  if (g_v048_double)
    {
      for (unsigned y = 0; y < g_panel_h; ++y)
        {
          memset(g_v048_fb[1] + y * g_pi.stride, 0, g_panel_w);
        }
    }

  up_clean_dcache((uintptr_t)g_pi.fbmem,
                  (uintptr_t)g_pi.fbmem + g_pi.stride * g_panel_h);
  if (g_v048_double)
    {
      up_clean_dcache((uintptr_t)g_v048_fb[1],
                      (uintptr_t)g_v048_fb[1] + g_pi.stride * g_panel_h);
    }
#endif

  return 0;
fail:
  printf("GENESIS V9.1: framebuffer init failed errno=%d\n", errno);
#ifdef GENESIS_SCANOUT_GUARD
  full_end();
#endif
  if (g_fd >= 0)
    {
      close(g_fd);
    }

  g_fd = -1;
  return -1;
}

/**
 * @brief Rasterize sprites in SAT order before mixing with plane priorities.
 * Clipped sprites consume fetch bandwidth. Raw X zero masks the rest of
 * the row only after a nonzero X has armed masking.
 */

static void
sprite_scanline(const struct genesis_vdp_s *v,
                const struct sprite_s *sprites,
                const uint8_t *indices, unsigned count, unsigned y,
                unsigned width, uint8_t low[320], uint8_t high[320])
{
  unsigned remaining = width;
  bool armed = false;

  for (unsigned i = 0; i < count; ++i)
    {
      const struct sprite_s *sp = &sprites[indices[i]];
      uint8_t *layer = (sp->attr & 0x8000u) ? high : low;
      int x0 = sp->x > 0 ? sp->x : 0;

      if (!remaining || (sp->x == -128 && armed))
        {
          break;
        }

      armed |= sp->x != -128;
      unsigned fetched = sp->w < remaining ? sp->w : remaining;

      remaining -= fetched;
      int x1 = sp->x + (int)fetched;

      if (x1 > (int)width)
        {
          x1 = (int)width;
        }

      if (x0 >= x1)
        {
          continue;
        }

      unsigned dy = (unsigned)((int)y - sp->y);

      if (sp->attr & 0x1000u)
        {
          dy = sp->h - 1u - dy;
        }

      unsigned tiles_y = sp->h >> 3;
      unsigned tile_y = dy >> 3;
      uint8_t palette = (uint8_t)(((sp->attr >> 13) & 3u) << 4);
      bool flip_x = (sp->attr & 0x0800u) != 0u;
      int x = x0;

      while (x < x1)
        {
          unsigned dx = (unsigned)(x - sp->x);
          unsigned sx = flip_x ? sp->w - 1u - dx : dx;
          unsigned tile
              = ((sp->attr & 0x07ffu) + (sx >> 3) * tiles_y + tile_y)
                & 0x07ffu;
          unsigned n = flip_x ? (sx & 7u) + 1u : 8u - (sx & 7u);

          if (n > (unsigned)(x1 - x))
            {
              n = (unsigned)(x1 - x);
            }

          if (tile_cached(tile))
            {
              const uint8_t *row = tile_row_cached(v, (uint16_t)tile, dy);
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
              if (g_empty[tile] & (1u << (dy & 7u)))
                {
                  x += (int)n;
                  continue;
                }
#endif

              unsigned tx = sx & 7u;

              for (unsigned k = 0; k < n; ++k)
                {
                  unsigned px = flip_x ? tx - k : tx + k;
                  uint8_t c = row[px];

                  if (c && !(low[x + k] | high[x + k]))
                    {
                      layer[x + (int)k] = (uint8_t)(palette | c);
                    }
                }
            }
          else
            {
              uint16_t entry = (uint16_t)((sp->attr & 0x6000u) | tile);

              for (unsigned k = 0; k < n; ++k)
                {
                  unsigned px = flip_x ? (sx - k) : (sx + k);
                  uint8_t c = tile_pixel(v, entry, px, dy);

                  if (c && !(low[x + k] | high[x + k]))
                    {
                      layer[x + (int)k] = c;
                    }
                }
            }

          x += (int)n;
        }
    }
}

int
genesis_render_snapshot(const char *device)
{
  return genesis_render_paced(device, NULL, NULL);
}

void
genesis_scan_report(void)
{
#ifdef GENESIS_SCANOUT_GUARD
  printf("LTDC flips=%u waits=%u fifo_windows=%u fifo_pending=%u\n",
         flips, stalls, g_fifo_windows,
         (unsigned)((GENESIS_LCD(0x38) & GENESIS_FIFO_UNDERRUN) != 0));
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  printf("Genesis DMA: bands sent=%u reused=%u\n",
         g_bands_sent, g_bands_reused);
#endif
  flips = stalls = 0;
#endif
}

/** @brief Keep the unmodified 64-index fast path for constant palettes. */

static void
palette_begin(struct genesis_raster_s *frame)
{
  if (!frame->changed)
    {
      memcpy(frame->colors, frame->cram[0], sizeof(frame->cram[0]));
      frame->used = 64;
      return;
    }

  memset(frame->slots, 0xff, sizeof(frame->slots));
  frame->used = 0;
}

/** @brief Assign visible colors once; approximate only after L8 fills up. */

static unsigned
palette_slot(struct genesis_raster_s *frame, uint16_t color)
{
  color &= 0xeee;
  unsigned key = ((color & 0x00e) >> 1) | ((color & 0x0e0) >> 2)
                 | ((color & 0xe00) >> 3);
  unsigned slot = frame->slots[key];

  if (slot != 0xffff)
    {
      return slot;
    }

  if (frame->used < 256)
    {
      slot = frame->used++;
      frame->colors[slot] = color;
    }
  else
    {
      unsigned best = ~0u;

      for (unsigned i = 0; i < 256; i++)
        {
          int c = frame->colors[i];
          int dr = (color & 15) - (c & 15);
          int dg = ((color >> 4) & 15) - ((c >> 4) & 15);
          int db = (color >> 8) - (c >> 8);
          unsigned distance = dr * dr + dg * dg + db * db;

          if (distance < best)
            {
              best = distance;
              slot = i;
            }
        }
    }

  frame->slots[key] = slot;
  return slot;
}

/** @brief Translate only pixels actually drawn, before scaling or DMA. */

static void
palette_row(struct genesis_raster_s *frame, unsigned y, uint8_t *row,
            unsigned width)
{
  const uint16_t *colors = frame->cram[frame->bank[y]];
  uint16_t map[64];

  memset(map, 0xff, sizeof(map));
  for (unsigned x = 0; x < width; x++)
    {
      unsigned index = row[x] & 63u;

      if (map[index] == 0xffff)
        {
          map[index] = palette_slot(frame, colors[index]);
        }

      row[x] = map[index];
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
int
genesis_render_paced(const char *device, void (*ready)(void *), void *arg)
{
  const struct genesis_vdp_s *v = genesis_vdp_state();

  ++g_render_attempts;
  if (g_render_attempts <= 1u)
    {
      printf("GENESIS V9.8.2: render enter attempt=%u device=%s\n",
             g_render_attempts, device ? device : "(null)");
    }

  struct sprite_s sprites[80];

  if (!v->raster)
    {
      return -EINVAL;
    }

  unsigned h40 = v->raster->wide;
  unsigned src_w = h40 ? 320u : 256u;
  unsigned cols = 0;
  unsigned rows = 0;
  unsigned nsp = 0;
  unsigned previous_sat = ~0u;
  unsigned nonzero = 0;
  unsigned sprite_pixels = 0;

  if (framebuffer_init(device) < 0)
    {
      printf(
          "GENESIS V9.8.2: render framebuffer init failed "
          "attempt=%u errno=%d\n",
          g_render_attempts, errno);
      return -1;
    }

  if (applied_mode != genesis_resolution)
    {
      struct genesis_viewport next = genesis_fit(
          g_panel_w, g_panel_h, genesis_resolution->w,
          genesis_resolution->h);

      if (!next.w || !next.h || next.pitch > 1024
          || (next.x & ~1u) + next.pitch > g_panel_w)
        {
          return -EINVAL;
        }

      g_output = next;
      applied_mode = genesis_resolution;
      clear_pages
          = 3; /* Clear each page only when it becomes the back buffer. */
    }

  /* Native snapshots may clear the full 320-byte row on mode changes.
   * Keep those diagnostics native when both H32 and H40 fit. Paced
   * presentation uses CPU scaling without the app-specific DMA2D path.
   */

  bool cpu_scale = g_panel_w < STAGE_STRIDE || g_panel_h < SRC_H;
#ifdef GENESIS_SCANOUT_GUARD
  if (ready)
    {
      if (full_begin() < 0)
        {
          return -ENODEV;
        }

      cpu_scale = false;
    }
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
  else
    {
      /* Native snapshots bypass the page history. */

      g_history.width[0] = 0;
      g_history.width[1] = 0;
    }
#endif
#else
  if (ready)
    {
      cpu_scale = true;
    }
#endif

  unsigned ox = (ready || cpu_scale) ? g_output.x : (g_panel_w - src_w) / 2u;
  unsigned oy = (ready || cpu_scale) ? g_output.y : (g_panel_h - SRC_H) / 2u;
  unsigned next_row = 0;
  static uint32_t cpu_line[STAGE_STRIDE / 4];
#if defined(CONFIG_STM32_LTDC_FB_DOUBLE_BUFFER) && defined(CONFIG_FB_SYNC)

  /* Do not touch the previous front buffer until the pending VBlank
   * transition has been confirmed. The 68000 has run between these calls.
   */

  if (g_v048_double && g_v048_pan_pending)
    {
      uint64_t wait_start = timestamp_us();
      int wait_rc = ioctl(g_fd, FBIO_WAITFORVSYNC, 0);
      uint64_t elapsed = timestamp_us() - wait_start;

      g_v048_wait_us += elapsed;
      if (elapsed > g_v048_wait_max_us)
        {
          g_v048_wait_max_us = elapsed;
        }

      ++g_v048_wait_count;
      if (wait_rc < 0)
        {
          printf("GENESIS V0.48b: deferred VSYNC failed errno=%d\n", errno);
          return -1;
        }

      g_v048_pan_pending = false;
    }
#endif

  /* Draw exclusively into the buffer not currently scanned by LTDC. */

  g_v048_draw_fb = g_v048_double ? g_v048_fb[g_v048_back] : g_v048_fb[0];
  if (cpu_scale)
    {
      clear_resized_page(g_v048_draw_fb,
                         g_v048_double && g_v048_back ? 2u : 1u);
    }

  uint64_t compose_start = timestamp_us();

  tile_cache_begin(v);
  if (g_render_attempts <= 1u)
    {
      printf("GENESIS V9.8.2: cache=%p ready=%u epoch=%u\n", g_tile_cache,
             (unsigned)(g_tile_cache != NULL),
             (unsigned)g_cache_reset_serial);
    }

  /* H32/H40 mode transitions leave the former centered rectangle behind. */

  bool resize = g_last_w && g_last_w != src_w;

  if (!ready && !cpu_scale && resize
#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D
      && !g_dma_enabled
#endif
  )
    {
      for (unsigned y = oy; y < oy + SRC_H; ++y)
        {
          memset(g_v048_draw_fb + y * g_pi.stride, 0, g_panel_w);
        }
    }

  g_last_w = src_w;
  struct genesis_raster_s *frame = v->raster;

  palette_begin(frame);
  for (unsigned y = 0; y < SRC_H; ++y)
    {
      const struct genesis_line_s *row = &v->raster->line[y];
      const uint8_t *reg = row->reg;
      bool column_scroll = (reg[11] & 4u) != 0;
      unsigned wide = reg[12] & 1u;
      unsigned width = wide ? 320u : 256u;
      unsigned sat = (reg[5] << 1) | wide;

      cols = plane_size(reg[16] & 3u);
      rows = plane_size((reg[16] >> 4) & 3u);
      if (sat != previous_sat)
        {
          previous_sat = sat;
          nsp = read_sprites(v, sprites, wide ? 80u : 64u, wide, reg[5]);
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
          index_sprites(sprites, nsp, wide ? 20u : 16u, width);
#endif
        }

      uint64_t v18_t = (ready ? 0 : timestamp_us());
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
      const uint8_t *visible = g_lines[y].ids;
      unsigned count = g_lines[y].count;
#else
      uint8_t visible[20];
      unsigned count = 0;

      for (unsigned i = 0; i < nsp; ++i)
        {
          if ((int)y >= sprites[i].y
              && (int)y < sprites[i].y + (int)sprites[i].h)
            {
              if (count >= (wide ? 20u : 16u))
                {
                  break;
                }

              visible[count++] = (uint8_t)i;
            }
        }
#endif

      /* Only clear writable sprite planes when rasterization is
       * required. All other scanlines share read-only zero planes.
       */

      uint8_t sprite_lo_storage[320];
      uint8_t sprite_hi_storage[320];
      const uint8_t *sprite_lo = g_v062_empty_sprite_row;
      const uint8_t *sprite_hi = g_v062_empty_sprite_row;
      const bool draw_sprites
          = count != 0u && (g_view == 0u || g_view == 4u || g_view == 5u);
      if (draw_sprites)
        {
          memset(sprite_lo_storage, 0, width);
          memset(sprite_hi_storage, 0, width);
          sprite_scanline(v, sprites, visible, count, y, width,
                          sprite_lo_storage, sprite_hi_storage);
          sprite_lo = sprite_lo_storage;
          sprite_hi = sprite_hi_storage;
        }

      g_v18_sprite_us += (ready ? 0 : timestamp_us()) - v18_t;
      v18_t = (ready ? 0 : timestamp_us());
      int hs_a = hscroll(v, 0, y);
      int hs_b = hscroll(v, 1, y);
      int vs_a = v->line_vsram[y][0] & 0x3ffu;
      int vs_b = v->line_vsram[y][1] & 0x3ffu;
      uint8_t *r0;

      if (cpu_scale)
        {
          r0 = (uint8_t *)cpu_line;
        }
#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D
      else if (g_dma_enabled)
        {
          r0 = g_dma_lines + y * STAGE_STRIDE;
        }
#endif
      else
        {
          r0 = g_v048_draw_fb + (oy + y) * g_pi.stride + ox;
        }

      if (!(reg[1] & 0x40u))
        {
          memset(r0, v->line_backdrop[y], width);
          goto emit_row;
        }

      /* Mix both planes directly into one native L8 row when the window
       * is absent and both planes have constant vertical scroll.
       */

      if (g_view == 0u && !column_scroll)
        {
          unsigned hx = (reg[17] & 31u) * 16u;
          unsigned vy = (reg[18] & 31u) * 8u;
          bool full_win = (reg[18] & 0x80u) ? y >= vy : y < vy;
          bool horizontal_win = (reg[17] & 0x80u) ? hx < width : hx != 0u;

          if (!full_win && !horizontal_win)
            {
              uint8_t *dst = r0;

              fused_scanline_fullscroll(v, y, width, cols, rows, hs_a, hs_b,
                                        vs_a, vs_b, sprite_lo,
                                        sprite_hi, draw_sprites, dst,
                                        &nonzero,
                                        &sprite_pixels);

              /* Fused mixing is included in background time. */

              g_v18_bg_us += (ready ? 0 : timestamp_us()) - v18_t;
              goto emit_row;
            }
        }

      /* Compose pre-rasterized plane rows; no VRAM tile lookups in
       * the final per-pixel priority/sprite mixer.
       */

      uint16_t a_plane[320];
      uint16_t b_plane[320];

      /* Select the constant-Y fast path only when the VDP
       * vertical column-scroll flag is clear.
       */

      if (!column_scroll)
        {
          background_scanline_fullscroll(v, 0u, y, width, cols, rows, hs_a,
                                         vs_a, a_plane);
          background_scanline_fullscroll(v, 1u, y, width, cols, rows, hs_b,
                                         vs_b, b_plane);
        }
      else
        {
          background_scanline(v, 0u, y, width, cols, rows, hs_a, row->column,
                              a_plane);
          background_scanline(v, 1u, y, width, cols, rows, hs_b, row->column,
                              b_plane);
        }

      g_v18_bg_us += (ready ? 0 : timestamp_us()) - v18_t;
      v18_t = (ready ? 0 : timestamp_us());

      /* Derive the enabled window region once per scanline, rather
       * than evaluating the register geometry for every source pixel.
       */

      unsigned hx = (reg[17] & 31u) * 16u;
      unsigned vy = (reg[18] & 31u) * 8u;
      bool full_window = (reg[18] & 0x80u) ? y >= vy : y < vy;
      unsigned wx0 = 0u;
      unsigned wx1 = 0u;

      if (full_window)
        {
          wx1 = width;
        }
      else if (reg[17] & 0x80u)
        {
          wx0 = hx < width ? hx : width;
          wx1 = width;
        }
      else
        {
          wx1 = hx < width ? hx : width;
        }

      if (wx1 > wx0)
        {
          window_scanline(v, y, wx0, wx1, wide, a_plane);
        }

      g_v18_window_us += (ready ? 0 : timestamp_us()) - v18_t;
      v18_t = (ready ? 0 : timestamp_us());

      /* Keep one byte per native pixel until the scaling step. */

      uint8_t *restrict dst0 = r0;
      const uint8_t backdrop = v->line_backdrop[y];

      if (g_view == 0u)
        {
          /* Take the first opaque pixel in priority order. Sprites win
           * ties, then plane A (including the window), then plane B.
           */

          for (unsigned x = 0; x < width; ++x)
            {
              uint16_t ap = a_plane[x];
              uint16_t bp = b_plane[x];
              uint8_t a = (uint8_t)ap;
              uint8_t b = (uint8_t)bp;
              uint8_t slo = sprite_lo[x];
              uint8_t shi = sprite_hi[x];
              unsigned pa = ap & 0x100u;
              unsigned pb = bp & 0x100u;

              uint8_t color;

              if (shi)
                {
                  color = shi;
                }
              else if (a && pa)
                {
                  color = a;
                }
              else if (b && pb)
                {
                  color = b;
                }
              else if (slo)
                {
                  color = slo;
                }
              else if (a)
                {
                  color = a;
                }
              else if (b)
                {
                  color = b;
                }
              else
                {
                  color = backdrop;
                }

              nonzero += (color != 0u);
              sprite_pixels += (slo != 0u || shi != 0u);
              dst0[x] = color;
            }

          g_v18_mix_us += (ready ? 0 : timestamp_us()) - v18_t;
          goto emit_row;
        }

      /* Diagnostic modes retain the original straightforward mixer. */

      for (unsigned x = 0; x < width; ++x)
        {
          uint16_t ap = a_plane[x];
          uint16_t bp = b_plane[x];
          uint8_t a = (uint8_t)ap;
          uint8_t b = (uint8_t)bp;
          unsigned pa = ap & 0x100u;
          unsigned pb = bp & 0x100u;
          uint8_t color = backdrop;

          if (g_view == 1u)
            {
              color = a ? a : color;
            }
          else if (g_view == 2u)
            {
              color = b ? b : color;
            }
          else if (g_view == 3u)
            {
              color = a ? (pa ? 0x2fu : 0x0fu)
                            : b ? (pb ? 0x3fu : 0x1fu) : 0;
            }
          else
            {
              if (g_view == 4u)
                {
                  b = 0;
                }

              if (g_view == 5u)
                {
                  a = 0;
                }

              if (b && !pb)
                {
                  color = b;
                }

              if (a && !pa)
                {
                  color = a;
                }

              uint8_t slo = sprite_lo[x];
              uint8_t shi = sprite_hi[x];

              if (slo)
                {
                  color = slo;
                }

              if (b && pb)
                {
                  color = b;
                }

              if (a && pa)
                {
                  color = a;
                }

              if (shi)
                {
                  color = shi;
                }

              if (slo || shi)
                {
                  ++sprite_pixels;
                }
            }

          if (color)
            {
              ++nonzero;
            }

          dst0[x] = color;
        }

      g_v18_mix_us += (ready ? 0 : timestamp_us()) - v18_t;

emit_row:
      if (width < src_w)
        {
          unsigned pad = (src_w - width) / 2;

          memmove(r0 + pad, r0, width);
          memset(r0, v->line_backdrop[y], pad);
          memset(r0 + pad + width, v->line_backdrop[y], pad);
        }

      if (frame->changed)
        {
          palette_row(frame, y, r0, src_w);
        }

      if (cpu_scale)
        {
          while (next_row < g_output.h && next_row * SRC_H / g_output.h == y)
            {
              uint8_t *dst
                  = g_v048_draw_fb + (oy + next_row) * g_pi.stride + ox;
              for (unsigned x = 0; x < g_output.w; x++)
                {
                  dst[x] = r0[x * src_w / g_output.w];
                }

              ++next_row;
            }
        }
    }

  bool publish = !g_palette_valid || g_last_count != frame->used
      || memcmp(g_last_cram, frame->colors,
                frame->used * sizeof(uint16_t)) != 0;

  if (publish)
    {
      for (unsigned i = 0; i < frame->used; ++i)
        {
          uint16_t c = frame->colors[i];

          g_red[i] = (uint8_t)((((c >> 1) & 7u) * 255u) / 7u);
          g_green[i] = (uint8_t)((((c >> 5) & 7u) * 255u) / 7u);
          g_blue[i] = (uint8_t)((((c >> 9) & 7u) * 255u) / 7u);
        }
    }

#ifdef GENESIS_SCANOUT_GUARD
  if (ready)
    {
      g_compose_us += timestamp_us() - compose_start;
      return full_show(src_w, ready, arg, publish ? frame : NULL);
    }
#endif

  if (publish && palette_publish(frame) < 0)
    {
      return -1;
    }

#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D
  if (!cpu_scale && g_dma_enabled)
    {
      g_compose_us += timestamp_us() - compose_start;

      /* Clear the side margins in staging, never on the live layer. */

      unsigned copy_w = src_w;

      if (resize && src_w < STAGE_STRIDE)
        {
          unsigned pad = (STAGE_STRIDE - src_w) / 2;

          for (unsigned y = 0; y < SRC_H; y++)
            {
              uint8_t *row = g_dma_lines + y * STAGE_STRIDE;

              memmove(row + pad, row, src_w);
              memset(row, 0, pad);
              memset(row + pad + src_w, 0, pad);
            }

          copy_w = STAGE_STRIDE;
        }

      if (ready)
        {
          ready(arg);
        }

      uint64_t dma_start = timestamp_us();
#ifdef CONFIG_ARCH_DCACHE
      up_clean_dcache((uintptr_t)g_dma_lines,
                      (uintptr_t)g_dma_lines + STAGE_STRIDE * SRC_H);
#endif
      g_v18_dma_cache_us += timestamp_us() - dma_start;
      uint64_t v18_copy_start = timestamp_us();
      uint8_t *dest
          = g_v048_draw_fb + oy * g_pi.stride + (g_panel_w - copy_w) / 2;
      int rc0 = stm32_dma2d_genesis_copy_l8x2(g_dma_lines, dest,
                                            STAGE_STRIDE,
                                            g_pi.stride, copy_w, SRC_H);
      int rc1 = 0;

      g_v18_dma_copy_us += timestamp_us() - v18_copy_start;
      uint32_t dma_elapsed = (uint32_t)(timestamp_us() - dma_start);

      g_transfer_us += dma_elapsed;
      if (dma_elapsed > g_dma_max_us)
        {
          g_dma_max_us = dma_elapsed;
        }

      if (rc0 != 0 || rc1 != 0)
        {
          ++g_dma_fail;
          printf("GENESIS V9.5: DMA2D failure (%d,%d), CPU fallback\n",
                 rc0, rc1);
          g_dma_enabled = false;

          /* Retry with CPU composition on the next snapshot. */

          return -1;
        }

      ++g_dma_ok;
    }
  else
    {
      g_compose_us += timestamp_us() - compose_start;
      ++g_cpu_fallback;
    }
#else
  g_compose_us += timestamp_us() - compose_start;
  ++g_cpu_fallback;
#endif
#ifdef CONFIG_ARCH_DCACHE

  /* Clean the cache lines covering the active rows. */

  uintptr_t begin = (uintptr_t)g_v048_draw_fb + oy * g_pi.stride + ox;
  unsigned height = cpu_scale ? g_output.h : SRC_H;
  unsigned width = cpu_scale ? g_output.w : src_w;
  uintptr_t end = begin + (height - 1u) * g_pi.stride + width;

  /* Round both ends outward to include partial cache lines. */

#ifdef CONFIG_GAMES_SEGA_GENESIS_DMA2D
  if (cpu_scale || !g_dma_enabled)
#endif
    {
      up_clean_dcache(begin & ~(uintptr_t)31u,
                      (end + 31u) & ~(uintptr_t)31u);
    }
#endif
#ifdef CONFIG_STM32_LTDC_FB_DOUBLE_BUFFER

  if (g_v048_double)
    {
      /* Submit pan now; defer waiting until the next render snapshot. */

      struct fb_planeinfo_s pan = g_pi;
      uint64_t pan_start = timestamp_us();
      int rc;

      pan.fbmem = g_v048_draw_fb;
      pan.xoffset = 0;
      pan.yoffset = 0;
      rc = ioctl(g_fd, FBIOPAN_DISPLAY, (unsigned long)(uintptr_t)&pan);
      g_v048_pan_us += timestamp_us() - pan_start;
      ++g_v048_pan_count;
      if (rc < 0)
        {
          printf("GENESIS V0.48b: LTDC pan failed errno=%d\n", errno);
          return -1;
        }

      g_v048_pan_pending = true;
      g_v048_back ^= 1u;
      if (!g_v048_reported)
        {
          printf("GENESIS V0.48a: LTDC double buffer active\n");
          g_v048_reported = true;
        }
    }
#endif

  if (cpu_scale && ready)
    {
      ready(arg);
    }

  ++g_render_calls;
  if ((g_render_calls % 100u) == 0u && g_v048_double)
    {
      printf(
          "GENESIS V0.48b VSYNC: renders=%u pans=%u waits=%u "
          "pan_avg_us=%llu wait_avg_us=%llu wait_max_us=%llu\n",
          g_render_calls, g_v048_pan_count, g_v048_wait_count,
          (unsigned long long)(g_v048_pan_us
                               / (g_v048_pan_count ? g_v048_pan_count : 1u)),
          (unsigned long long)(g_v048_wait_us

              / (g_v048_wait_count ? g_v048_wait_count : 1u)),
          (unsigned long long)g_v048_wait_max_us);
    }

  if (g_render_calls == 1u)
    {
      printf(
          "GENESIS V9.1: render=%u mode=%s view=%u sprites=%u "
          "sprite_pixels=%u nonzero=%u plane=%ux%u "
          "A=%04lx B=%04lx SAT=%04lx WIN=%04lx R17=%02x R18=%02x "
          "H=%04x V=%04x\n",
          g_render_calls, h40 ? "H40" : "H32", g_view, nsp, sprite_pixels,
          nonzero, cols, rows,
          (unsigned long)(((uint32_t)(v->reg[2] & 0x38u) << 10) & 65535u),
          (unsigned long)(((uint32_t)(v->reg[4] & 7u) << 13) & 65535u),
          (unsigned long)(((uint32_t)(v->reg[5] & (h40 ? 0x7eu : 0x7fu))
                          << 9)
                          & 65535u),
          (unsigned long)(((uint32_t)(v->reg[3] & (h40 ? 0x3cu : 0x3eu))
                          << 10)
                          & 65535u),
          v->reg[17], v->reg[18],
          (unsigned)vrword(v, ((uint32_t)v->reg[13] & 0x3fu) << 10),
          v->vsram[0]);
    }

  return 0;
}
