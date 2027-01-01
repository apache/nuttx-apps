/****************************************************************************
 * apps/games/sega_genesis/src/genesis_wait.h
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
 * @file genesis_wait.h
 * @brief Identify side-effect-free 68000 work RAM polling loops.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_WAIT_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_WAIT_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stddef.h>
#include <stdint.h>

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/**
 * @brief Decode CMP, TST or immediate BTST followed by BEQ/BNE back.
 * @param[out] reg Optional address register index, or -1 for absolute RAM.
 * @return Poll length in bytes, or zero for an unsafe or incomplete pair.
 *
 * With no register output, accept only statically resolved work RAM.
 * The caller must validate (An) against live CPU state on every slice.
 */

static inline unsigned
genesis_decode_poll(const uint8_t *rom, size_t size, unsigned pc, int *reg)
{
  if (!rom || (pc & 1u) || pc >= size || size - pc < 4)
    return 0;

  const uint8_t *p = rom + pc;
  unsigned op = ((unsigned)p[0] << 8) | p[1];
  int btst = (op & 0xffc0u) == 0x0800u;
  if (!btst && (op & 0xf180u) != 0xb000u && (op & 0xff80u) != 0x4a00u)
    return 0;

  unsigned ea = op & 0x3fu;
  unsigned len = btst ? 4 : 2; /* Include the immediate bit number. */
  int index = -1;
  if ((ea & 0x38u) == 0x10u && reg)
    {
      index = ea & 7u;
      if (size - pc < len + 2)
        return 0;
    }
  else if (ea == 0x38u || ea == 0x39u)
    {
      /* Absolute short sign extends; absolute long uses a 24-bit bus. */

      len += ea == 0x38u ? 2 : 4;
      if (size - pc < len + 2 || ((op & 0x40u) && (p[len - 1] & 1u)))
        return 0;
      if (ea == 0x38u ? p[len - 2] < 0x80 : p[len - 3] != 0xff)
        return 0;
    }
  else
    return 0;

  if ((p[len] != 0x66 && p[len] != 0x67) || p[len + 1] != 256 - len - 2)
    return 0;
  if (reg)
    *reg = index;
  return len;
}

/** @brief Return the length of a statically verified absolute RAM poll. */

static inline unsigned
genesis_poll_size(const uint8_t *rom, size_t size, unsigned pc)
{
  return genesis_decode_poll(rom, size, pc, NULL);
}

/** @brief Account only for complete compare and branch pairs. */

static inline int
genesis_wait_cycles(int left, int first, int branch)
{
  int pair = first + branch;
  return pair > 0 && left >= pair ? left - left % pair : 0;
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_WAIT_H */
