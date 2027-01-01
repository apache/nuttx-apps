/****************************************************************************
 * apps/games/sega_genesis/src/genesis_scale.h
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
 * @file genesis_scale.h
 * @brief Fit an L8 viewport and scale source rows into aligned DMA bands.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SCALE_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SCALE_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>
#include <string.h>

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct genesis_viewport
{
  unsigned x;     /**< Left edge in panel pixels. */
  unsigned y;     /**< Top edge in panel pixels. */
  unsigned w;     /**< Visible width without padding, in pixels. */
  unsigned h;     /**< Visible height in pixels. */
  unsigned pitch; /**< Bytes per staged row, including DMA padding. */
};

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/**
 * @brief Center the requested viewport, shrinking it only when needed.
 *
 * Pack whole words in SRAM. DMA2D starts on an even byte, so an odd
 * left margin needs one leading black pixel (e.g. 750 on 1024).
 * @param pw Physical panel width in pixels.
 * @param ph Physical panel height in pixels.
 * @param w Requested width in pixels.
 * @param h Requested height in pixels.
 * @return Visible rectangle and word-aligned staging pitch in bytes.
 */

static inline struct genesis_viewport
genesis_fit(unsigned pw, unsigned ph, unsigned w, unsigned h)
{
  struct genesis_viewport v =
    {
      0, 0, w, h, 0
    };
  if (pw < w || ph < h)
    {
      if (pw * h <= ph * w)
        {
          v.w = pw;
          v.h = pw * h / w;
        }
      else
        {
          v.w = ph * w / h;
          v.h = ph;
        }
    }
  v.x = (pw - v.w) / 2;
  v.y = (ph - v.h) / 2;
  v.pitch = (v.w + (v.x & 1u) + 3u) & ~3u;
  return v;
}

/**
 * @brief Limit a DMA band to eight rows or the remaining viewport height.
 */

static inline unsigned
genesis_band_rows(unsigned y, unsigned h)
{
  return h - y < 8 ? h - y : 8;
}

#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
/** Native L8 images corresponding to the two physical scanout pages. */

struct genesis_history
{
  uint8_t *image[2];
  struct genesis_viewport viewport[2];
  unsigned width[2];
};

/**
 * @brief Split one staging allocation into a working frame and two shadows.
 */

static inline void
genesis_history_init(struct genesis_history *h, uint8_t *base,
                     unsigned bytes)
{
  *h = (struct genesis_history)
    {
      .image =
        {
          base + bytes, base + 2 * bytes
        }
    };
}

/**
 * @brief Invalidate before writing; an interrupted transfer must not be
 * reused.
 */

static inline const uint8_t *
genesis_previous(struct genesis_history *h, unsigned page, unsigned width,
                 struct genesis_viewport v, unsigned cleared)
{
  struct genesis_viewport prev = h->viewport[page];
  unsigned old_width = h->width[page];
  h->width[page] = 0;
  if (cleared || old_width != width || v.w != prev.w || v.h != prev.h
      || v.x != prev.x || v.y != prev.y || v.pitch != prev.pitch)
    return NULL;
  return h->image[page];
}

/**
 * @brief Compare all source rows covered by a band, including shared edges.
 */

static inline int
genesis_band_equal(const uint8_t *src, const uint8_t *old, unsigned width,
                   unsigned start, unsigned count, unsigned height)
{
  if (!old)
    return 0;
  unsigned first = start * 224u / height;
  unsigned last = (start + count - 1u) * 224u / height;
  for (unsigned y = first; y <= last; y++)
    {
      /* Both staging images and every 320-byte row are 32-byte aligned.
       * H32 and H40 span whole groups of four words. Avoid the bytewise
       * debug libc loop and stop on the first differing group.
       */

      typedef uint32_t alias_word __attribute__((__may_alias__));
      const alias_word *a = (const alias_word *)(src + y * 320);
      const alias_word *b = (const alias_word *)(old + y * 320);
      for (unsigned i = 0; i < width / 4; i += 4)
        {
          uint32_t diff = (a[i] ^ b[i]) | (a[i + 1] ^ b[i + 1])
                          | (a[i + 2] ^ b[i + 2]) | (a[i + 3] ^ b[i + 3]);
          if (diff)
            return 0;
        }
    }
  return 1;
}

/**
 * @brief Publish the finished image and recycle the old one without
 * copying.
 */

static inline uint8_t *
genesis_commit_page(struct genesis_history *h, unsigned page, uint8_t *src,
                    unsigned width, struct genesis_viewport v)
{
  uint8_t *next = h->image[page];
  h->image[page] = src;
  h->width[page] = width;
  h->viewport[page] = v;
  return next;
}

/** @brief Rebuild the nearest-neighbor table only when a width changes. */

static inline const uint16_t *
genesis_columns(unsigned source, unsigned output)
{
  static uint16_t column[1024];
  static unsigned last_source;
  static unsigned last_output;
  if (source != last_source || output != last_output)
    {
      for (unsigned x = 0; x < output; x++)
        column[x] = x * source / output;
      last_source = source;
      last_output = output;
    }
  return column;
}
#endif

/**
 * @brief Scale one band of indexed pixels using nearest-neighbor sampling.
 *
 * Exact nearest-neighbour scaling of the whole Genesis image to L8.
 * Keep each band in AXI SRAM for DMA2D.
 * @param[out] dst Word-aligned buffer with room for count rows at the padded
 *     pitch.
 * @param src Source image with 224 rows and a 320-byte stride.
 * @param width Active source width: 256 (H32) or 320 (H40).
 * @param start First output row relative to the viewport.
 * @param count Number of output rows in this band.
 * @param v Destination rectangle and staging pitch.
 */

static inline void
genesis_band(uint32_t *dst, const uint8_t *src, unsigned width,
             unsigned start, unsigned count, struct genesis_viewport v)
{
  for (unsigned j = 0; j < count; j++)
    {
      unsigned y = (start + j) * 224u / v.h;
      uint32_t *row = dst + j * (v.pitch / 4);
      /* SDRAM is device-mapped: read each aligned word once, and build
       * duplicate lines entirely in SRAM without calling debug memcpy.
       */

      if (j && y == (start + j - 1) * 224u / v.h)
        {
          const uint32_t *prev = row - (v.pitch / 4);
          unsigned i = 0;
          for (; i < (v.pitch / 4 & ~3u); i += 4)
            {
              row[i] = prev[i];
              row[i + 1] = prev[i + 1];
              row[i + 2] = prev[i + 2];
              row[i + 3] = prev[i + 3];
            }
          for (; i < v.pitch / 4; i++)
            row[i] = prev[i];
          continue;
        }
      const volatile uint32_t *words
          = (const volatile uint32_t *)(src + y * 320);
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
      /* At native or double width, avoid the column lookup and byte
       * stores. Each aligned SDRAM read supplies four source pixels.
       * Odd margins still need the generic leading padding pixel.
       */

      if (!(v.x & 1u) && v.w == width)
        {
          for (unsigned i = 0; i < width / 4; i++)
            {
              row[i] = words[i];
            }

          continue;
        }

      if (!(v.x & 1u) && v.w == width * 2u)
        {
          for (unsigned i = 0; i < width / 4; i++)
            {
              uint32_t p = words[i];
              uint32_t lo = (p & 255u) | ((p & 0xff00u) << 8);
              uint32_t hi = ((p >> 16) & 255u) | ((p >> 8) & 0xff0000u);

              row[2 * i] = lo | (lo << 8);
              row[2 * i + 1] = hi | (hi << 8);
            }

          continue;
        }
#endif
      if (v.w != 1024)
        {
          uint32_t local[80];
          for (unsigned i = 0; i < width / 4; i++)
            local[i] = words[i];
          const uint8_t *line = (const uint8_t *)local;
          uint8_t *out = (uint8_t *)row;
          row[0] = row[v.pitch / 4 - 1] = 0;
          out += v.x & 1u;
#ifdef CONFIG_GAMES_SEGA_GENESIS_FAST_RENDER
          const uint16_t *column = genesis_columns(width, v.w);
          for (unsigned x = 0; x < v.w; x++)
            out[x] = line[column[x]];
#else
          for (unsigned x = 0; x < v.w; x++)
            out[x] = line[x * width / v.w];
#endif
        }
      else if (width == 256)
        {
          for (unsigned i = 0; i < 64; i++)
            {
              uint32_t p = words[i];
              row[4 * i] = (p & 255u) * 0x01010101u;
              row[4 * i + 1] = ((p >> 8) & 255u) * 0x01010101u;
              row[4 * i + 2] = ((p >> 16) & 255u) * 0x01010101u;
              row[4 * i + 3] = (p >> 24) * 0x01010101u;
            }
        }
      else
        {
          uint32_t local[80];
          for (unsigned i = 0; i < 80; i++)
            local[i] = words[i];
          const uint8_t *line = (const uint8_t *)local;

          /* Five H40 pixels expand to 4,3,3,3,3 samples (little endian). */

          for (unsigned i = 0; i < 64; i++)
            {
              const uint8_t *p = line + i * 5;
              row[4 * i] = p[0] * 0x01010101u;
              row[4 * i + 1] = p[1] * 0x010101u | (uint32_t)p[2] << 24;
              row[4 * i + 2] = p[2] * 0x0101u | p[3] * 0x01010000u;
              row[4 * i + 3] = p[3] | p[4] * 0x01010100u;
            }
        }
    }
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SCALE_H */
