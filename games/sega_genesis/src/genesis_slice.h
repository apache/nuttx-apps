/****************************************************************************
 * apps/games/sega_genesis/src/genesis_slice.h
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
 * @file genesis_slice.h
 * @brief Execute one CPU time slice with optional polling-loop acceleration.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SLICE_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SLICE_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "m68k.h"
#include "genesis_wait.h"

/****************************************************************************
 * Public Types
 ****************************************************************************/

/** @brief Zero once per game. Both counters wrap modulo 2^32. */

struct genesis_idle
{
  uint32_t hits;   /**< Slices with at least one skipped pair. */
  uint32_t cycles; /**< Total skipped 68000 cycles. */
};

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/* No device or interrupt updates occur within a scanline slice. Only skip
 * complete, side-effect-free repetitions after Musashi itself executed the
 * validated RAM poll and took the branch. Run any remainder normally.
 */

/**
 * @brief Run a CPU slice without crossing a device update during a skipped
 *     loop.
 * @param budget Requested number of 68000 cycles.
 * @param rom Read-only cartridge bytes.
 * @param size Size of the mapped image in bytes.
 * @param[in,out] idle Optional per-game acceleration counters.
 * @param[in,out] offset Scanline cycles preceding the current Musashi call.
 * @return Cycles consumed, or a nonpositive result if execution stops.
 */

static inline int
genesis_execute_timed(int budget, const uint8_t *rom, size_t size,
                      struct genesis_idle *idle, unsigned *offset)
{
  unsigned pc = m68k_get_reg(NULL, M68K_REG_PC);
  if (!rom || (pc & 1u) || pc >= size || size - pc < 2)
    return m68k_execute(budget);

  /* A slice can also start on the branch. Decode its target, but never
   * infer the current condition codes from an earlier slice.
   */

  int prefix = 0;
  unsigned back = 0;
  if (rom[pc] == 0x66 || rom[pc] == 0x67)
    {
      /* Bcc.S displacements are relative to the next word. */

      back = 256u - rom[pc + 1] - 2u;
      if (back > pc || back < 2 || back > 8)
        return m68k_execute(budget);
      pc -= back;
    }

  int reg;
  unsigned len = genesis_decode_poll(rom, size, pc, &reg);
  if (!len || (back && back != len)
      || (m68k_get_reg(NULL, M68K_REG_SR) & 0xc000u))
    return m68k_execute(budget);
  if (reg >= 0)
    {
      unsigned address = m68k_get_reg(NULL, M68K_REG_A0 + reg) & 0xffffffu;
      if (address < 0xff0000u || ((rom[pc + 1] & 0x40u) && (address & 1u)))
        return m68k_execute(budget);
    }

  /* m68k_cycles_run() restarts at each execute. Keep the line carry
   * and include all prior instructions and skipped pairs in HV reads.
   */

  unsigned base = *offset;
  if (back)
    {
      prefix = m68k_execute(1);
      if (prefix <= 0 || prefix >= budget)
        return prefix;
      *offset = base + (unsigned)prefix;
      if (prefix != 10 || m68k_get_reg(NULL, M68K_REG_PC) != pc)
        {
          int tail = m68k_execute(budget - prefix);
          return tail > 0 ? prefix + tail : tail;
        }
    }

  /* On the 68000 these RAM polls take 8 cycles plus 4 per extension
   * word (including the BTST immediate). Reject exception overhead.
   */

  int first = m68k_execute(1);
  if (first <= 0)
    return first;
  int used = prefix + first;
  if (used >= budget)
    return used;
  if (first == 4 + 2 * (int)len &&
      m68k_get_reg(NULL, M68K_REG_PC) == pc + len)
    {
      *offset = base + (unsigned)used;
      int branch = m68k_execute(1);
      if (branch <= 0)
        return branch;
      used += branch;
      if (branch == 10 && m68k_get_reg(NULL, M68K_REG_PC) == pc)
        {
          int skipped = genesis_wait_cycles(budget - used, first, branch);
          if (skipped && idle)
            {
              idle->hits++;
              idle->cycles += (uint32_t)skipped;
            }
          used += skipped;
        }
    }
  if (used >= budget)
    return used;
  *offset = base + (unsigned)used;
  int tail = m68k_execute(budget - used);
  return tail > 0 ? used + tail : tail;
}

/** @brief Track idle statistics without exposing scanline timing. */

static inline int
genesis_execute_tracked(int budget, const uint8_t *rom, size_t size,
                        struct genesis_idle *idle)
{
  unsigned offset = 0;
  return genesis_execute_timed(budget, rom, size, idle, &offset);
}

/** @brief Execute the same slice without recording statistics. */

static inline int
genesis_execute_slice(int budget, const uint8_t *rom, size_t size)
{
  return genesis_execute_tracked(budget, rom, size, NULL);
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SLICE_H */
