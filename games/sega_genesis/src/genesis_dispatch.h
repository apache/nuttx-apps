/****************************************************************************
 * apps/games/sega_genesis/src/genesis_dispatch.h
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
 * @file genesis_dispatch.h
 * @brief Memoize immutable ROM fetches in the private 68000 interpreter.
 *
 * Included only by the generated build copy of m68kcpu.c. The Genesis bus
 * never asserts an external bus error, so ROM hits need no D/A rollback
 * snapshot. Keep the standard path for RAM, peripherals and odd addresses.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_DISPATCH_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_DISPATCH_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>
#include <string.h>
#include "genesis_musashi.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if M68K_EMULATE_PREFETCH || M68K_EMULATE_FC || M68K_EMULATE_ADDRESS_ERROR || M68K_EMULATE_PMMU
#  error "Direct dispatch requires the flat Genesis bus configuration"
#endif

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct genesis_opcode
{
  void (*handler)(void);
  uint32_t tag;    /**< Even cartridge offset plus one; zero means empty. */
  uint16_t opcode;
  uint8_t cost;
};

/****************************************************************************
 * Public Data
 ****************************************************************************/

#ifdef GENESIS_LOCAL
GENESIS_LOCAL
#endif
static struct genesis_opcode g_dispatch[512];
static uint32_t g_fetch_limit;

/* The handler and its base cycle cost depend only on the opcode for the
 * fixed 68000 core. Keep these pairs in ordinary SRAM, not in the small
 * DTCM section. This never caches operands or instruction sequences.
 */

struct genesis_decode
{
  void (*handler)(void);
  uint16_t opcode;
  uint8_t cost;
};

static struct genesis_decode g_decode[4096];
#ifdef GENESIS_COUNT_FETCHES
unsigned genesis_decode_misses;
#endif

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/** @brief Share one decoded instruction across unrelated ROM addresses. */

static inline void
genesis_decode_slot(struct genesis_opcode *slot, unsigned op)
{
  unsigned index = (op * 0x9e3779b1u) >> 20;
  struct genesis_decode *entry = &g_decode[index];

  if (!entry->handler || entry->opcode != op)
    {
      entry->handler = m68ki_instruction_jump_table[op];
      entry->cost = CYC_INSTRUCTION[op];
      entry->opcode = op;
#ifdef GENESIS_COUNT_FETCHES
      ++genesis_decode_misses;
#endif
    }

  slot->opcode = op;
  slot->handler = entry->handler;
  slot->cost = entry->cost;
}

#ifdef GENESIS_BLOCKS
#  if M68K_EMULATE_TRACE || M68K_INSTRUCTION_HOOK
#    error "Block replay requires per-instruction hooks and trace disabled"
#  endif

/* Keep these in ordinary SRAM, outside the fixed DTCM allocation. */

struct genesis_block
{
  struct genesis_opcode op[6];
  unsigned count;
};

static struct genesis_block g_blocks[128];
#  ifdef GENESIS_COUNT_FETCHES
unsigned genesis_block_steps;
#  endif
#endif
#ifdef GENESIS_COUNT_FETCHES
unsigned genesis_fetch_hits;
unsigned genesis_fetch_misses;
#endif

/** @brief Discard cached handlers and bound fetches to size bytes. */

void genesis_dispatch_reset(size_t size)
{
  g_fetch_limit = size > 1 ? (uint32_t)(size - 1) : 0;
  memset(g_dispatch, 0, sizeof(g_dispatch));
  memset(g_decode, 0, sizeof(g_decode));
#ifdef GENESIS_BLOCKS
  memset(g_blocks, 0, sizeof(g_blocks));
#  ifdef GENESIS_COUNT_FETCHES
  if (size)
    genesis_block_steps = 0;
#  endif
#endif
#ifdef GENESIS_COUNT_FETCHES
  if (size)
    genesis_fetch_hits = genesis_fetch_misses = genesis_decode_misses = 0;
#endif
}

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

#ifdef GENESIS_BLOCKS
/**
 * @brief Replay or learn a short sequence of decoded ROM instructions.
 *
 * Enter only on a dispatch hit. Training follows actual handlers, never a
 * speculative operand fetch. Each successor must match the observed PC;
 * return to Musashi on a side exit, stop, or exhausted scanline budget.
 */

static inline void
genesis_run_block(uint32_t address, const struct genesis_opcode *slot)
{
  struct genesis_block *block =
    &g_blocks[((address >> 1) ^ (address >> 8)) & 127u];
  unsigned count = block->count;
  if (count && block->op[0].tag == address + 1)
    {
      for (unsigned i = 0; i < count; i++)
        {
          const struct genesis_opcode *op = &block->op[i];
          if ((REG_PC & 0x00ffffffu) + 1 != op->tag)
            break;
          REG_PPC = REG_PC;
          REG_PC += 2;
          REG_IR = op->opcode;
          op->handler();
          USE_CYCLES(op->cost);
#ifdef GENESIS_COUNT_FETCHES
          genesis_block_steps += i != 0;
#endif
          if (GET_CYCLES() <= 0 || CPU_STOPPED)
            break;
        }

      return;
    }

  count = 0;
  do
    {
      block->op[count++] = *slot;
      REG_PPC = REG_PC;
      REG_PC += 2;
      REG_IR = slot->opcode;
      slot->handler();
      USE_CYCLES(slot->cost);
      if (GET_CYCLES() <= 0 || CPU_STOPPED || count == 6)
        break;
      uint32_t next = REG_PC & 0x00ffffffu;
      if ((next & 1u) || next <= address || next - address > 10)
        break;
      address = next;
      slot = &g_dispatch[(address >> 1) & 511u];
    }
  while (slot->tag == address + 1);
  block->count = count > 1 ? count : 0;
}
#endif

/** @brief Execute from immutable ROM, retaining Musashi operand reads. */

static inline int genesis_dispatch_rom(void)
{
  uint32_t address = REG_PC & 0x00ffffffu;
  if ((address & 1u) || address >= g_fetch_limit)
    {
      return 0;
    }

  struct genesis_opcode *slot = &g_dispatch[(address >> 1) & 511u];
  if (slot->tag != address + 1)
    {
      unsigned op = m68k_read_memory_16(address);
      genesis_decode_slot(slot, op);
      slot->tag = address + 1;
#ifdef GENESIS_COUNT_FETCHES
      ++genesis_fetch_misses;
#endif
    }
  else
    {
#ifdef GENESIS_COUNT_FETCHES
      ++genesis_fetch_hits;
#endif
#ifdef GENESIS_BLOCKS
      genesis_run_block(address, slot);
      return 1;
#endif
    }

  REG_PC += 2;
  REG_IR = slot->opcode;
  unsigned cost = slot->cost;
  slot->handler();
  USE_CYCLES(cost);
  return 1;
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_DISPATCH_H */
