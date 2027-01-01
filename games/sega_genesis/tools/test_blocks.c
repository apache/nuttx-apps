/****************************************************************************
 * apps/games/sega_genesis/tools/test_blocks.c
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
 * @file test_blocks.c
 * @brief Exercise cached execution boundaries
 *        independently of the ROM replay.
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
#define GENESIS_BLOCKS 1
#define GENESIS_COUNT_FETCHES 1
#define GET_CYCLES() cycles
#define USE_CYCLES(n) (cycles -= (int)(n))

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int cycles;
static int branch;
static int visits;
static int reads;
static unsigned REG_PC;
static unsigned REG_PPC;
static unsigned REG_IR;
static unsigned CPU_STOPPED;
static unsigned char CYC_INSTRUCTION[] =
{
  4, 6
};
static unsigned image[16];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static unsigned m68k_read_memory_16(unsigned a)
{
  assert(a < sizeof(image) / 2 && !(a & 1));
  reads++;
  return image[a / 2];
}

static void step(void)
{
  assert(REG_PC == REG_PPC + 2 && REG_IR == image[REG_PPC / 2]);
  visits++;
  if (REG_PPC == 2 && branch)
    {
      REG_PC = 24;
    }
}

static void (*m68ki_instruction_jump_table[])(void) =
{
  step, step
};

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_dispatch.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void run(int budget)
{
  REG_PC = 0;
  visits = 0;
  cycles = budget;
  while (cycles > 0)
    {
      REG_PPC = REG_PC;
      assert(genesis_dispatch_rom());
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  genesis_dispatch_reset(32);
  for (int i = 0; i < 10; i++)
    {
      run(24);
    }

  assert(genesis_block_steps > 0 && reads == 6);
  for (int n = 1; n <= 24; n++)
    {
      run(n);
      assert(visits == (n + 3) / 4 && REG_PC == 2u * visits);
      assert(cycles == n - 4 * visits);
    }

  branch = 1;
  run(12);
  assert(REG_PC == 26 && visits == 3);
  branch = 0;
  image[0] = 1;
  genesis_dispatch_reset(32);
  run(5);
  assert(visits == 1 && cycles == -1);
  REG_PC = 1;
  assert(!genesis_dispatch_rom());
  REG_PC = 32;
  assert(!genesis_dispatch_rom());
  genesis_dispatch_reset(0);
  REG_PC = 0;
  assert(!genesis_dispatch_rom());
  puts(
      "PASS block replay, cycle budgets, branch exit and cartridge change");
}
