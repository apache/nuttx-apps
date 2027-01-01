/****************************************************************************
 * apps/games/sega_genesis/tools/test_decode.c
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
 * @file test_decode.c
 * @brief Bound external table reads when ROM addresses alias one PC slot.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdio.h>
#include <stdint.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define GENESIS_FAST_DISPATCH 1
#define USE_CYCLES(n) (cycles -= (n))

/****************************************************************************
 * Private Data
 ****************************************************************************/

static unsigned REG_PC;
static unsigned REG_IR;
static unsigned opcode;
static unsigned lookups;
static unsigned calls;
static int cycles;
static uint8_t costs[65536];
static void (*handlers[65536])(void);
#define CYC_INSTRUCTION (lookups++, costs)
#define m68ki_instruction_jump_table (lookups++, handlers)

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static unsigned m68k_read_memory_16(unsigned address)
{
  assert(address == REG_PC);
  return opcode;
}

static void step(void)
{
  assert(REG_IR == opcode);
  calls++;
}

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_dispatch.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  genesis_dispatch_reset(65536);
  handlers[0] = step;
  costs[0] = 4;
  for (unsigned i = 0; i < 64; i++)
    {
      REG_PC = i * 1024;
      assert(genesis_dispatch_rom());
    }

  assert(calls == 64 && cycles == -256);
  printf("External table reads: %u\n", lookups);
  assert(lookups == 2);
  genesis_dispatch_reset(131072);
  for (opcode = 0; opcode <= 65535; opcode++)
    {
      handlers[opcode] = step;
      costs[opcode] = (uint8_t)(opcode ^ (opcode >> 8));
      cycles = costs[opcode];
      REG_PC = opcode * 2;
      assert(genesis_dispatch_rom() && cycles == 0);
      assert(REG_PC == opcode * 2 + 2);
    }

  assert(calls == 65600);
  puts("PASS all opcode tags and costs");
}
