/****************************************************************************
 * apps/games/sega_genesis/src/genesis_pipeline.h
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
 * @file genesis_pipeline.h
 * @brief Stage the next changed LCD band during the current DMA2D transfer.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_PIPELINE_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_PIPELINE_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_scale.h"

/****************************************************************************
 * Public Data
 ****************************************************************************/

/* The single foreground launcher owns both DMA-visible AXI SRAM slots. */

static uint32_t g_dma_band[2][8 * 1024 / 4] __attribute__((aligned(32)));

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct genesis_pipe
{
  const uint8_t *src;
  const uint8_t *old;
  struct genesis_viewport v;
  unsigned width;
  unsigned next;
  unsigned slot;
  unsigned y;
  unsigned rows;
  unsigned sent;
  unsigned reused;
  unsigned bytes;
};

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/**
 * @brief Prepare one band in task context; never block or issue DMA here.
 */

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
static void
genesis_prepare_band(void *arg)
{
  struct genesis_pipe *p = arg;

  p->rows = 0;
  while (p->next < p->v.h)
    {
      unsigned y = p->next;
      unsigned rows = genesis_band_rows(y, p->v.h);

      p->next += rows;
      if (genesis_band_equal(p->src, p->old, p->width, y, rows, p->v.h))
        {
          p->reused++;
          continue;
        }

      p->slot ^= 1u;
      p->y = y;
      p->rows = rows;
      genesis_band(g_dma_band[p->slot], p->src, p->width, y, rows, p->v);
      return;
    }
}

/**
 * @brief Drain each transfer before reusing its slot or publishing the
 * page.
 */

static int
genesis_pipeline(struct genesis_pipe *p, uint8_t *view, unsigned stride)
{
  genesis_prepare_band(p);
  while (p->rows)
    {
      uint32_t *band = g_dma_band[p->slot];
      unsigned bytes = p->rows * p->v.pitch;
#if defined(CONFIG_ARCH_DCACHE) && !defined(CONFIG_ARCH_DCACHE_WRITETHROUGH)
      up_clean_dcache((uintptr_t)band,
                      (uintptr_t)band + ((bytes + 31u) & ~31u));
#endif
#ifdef __arm__
      __asm__ volatile ("dsb sy" ::: "memory");
#endif
      int ret = stm32_dma2d_genesis_pipeline(band, view + p->y * stride,
                                            p->v.pitch, stride, p->v.pitch,
                                            p->rows, genesis_prepare_band,
                                            p);

      if (ret < 0)
        {
          return ret;
        }

      p->sent++;
      p->bytes += bytes;
    }

  return 0;
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_PIPELINE_H */
