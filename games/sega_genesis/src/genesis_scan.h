/****************************************************************************
 * apps/games/sega_genesis/src/genesis_scan.h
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
 * @file genesis_scan.h
 * @brief Compute LTDC scanout safety margins and layer window registers.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SCAN_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SCAN_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct genesis_window
{
  uint32_t x;
  uint32_t y;
  uint32_t addr;
  uint32_t pitch;
  uint32_t rows;
};

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/**
 * @brief Check whether scanout is too close to the pending DMA rectangle.
 *
 * CPSR counts from sync, not the top of the visible panel. Require
 * more than 80 lines of lead time for the staged DMA2D rectangle.
 */

static inline int
genesis_scan_busy(unsigned line, unsigned first, unsigned height)
{
  return line < first + height && line + 80u >= first;
}

/* L8, 1024x600. Keep pitch and use whole 64-byte bursts around H32/H40. */

/**
 * @brief Derive a centered native layer window while preserving the original
 *     stride.
 */

static inline struct genesis_window
genesis_view(struct genesis_window v)
{
  unsigned x = (v.x & 0xffffu) + 320u;
  unsigned y = (v.y & 0xffffu) + 188u;

  v.x = ((x + 383u) << 16) | x;
  v.y = ((y + 223u) << 16) | y;
  v.addr += 188u * (v.pitch >> 16) + 320u;
  v.pitch = (v.pitch & 0xffff0000u) | 387u; /* LTDC length includes three */
  v.rows = 224;
  return v;
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SCAN_H */
