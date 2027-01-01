/****************************************************************************
 * apps/games/sega_genesis/tools/test_sound.c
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
 * @file test_sound.c
 * @brief Exercise a silent shared-RAM exchange without a cartridge.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "genesis_rom_bus.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define RAM_SIZE 65536u
#define GENESIS_LINE_CYCLES 488u

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct
{
  uint8_t ram[RAM_SIZE + 8192];
  uint8_t rom[32];
  size_t romlen;
} g;

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_sound.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  static const uint8_t program[] =
  {
    0x3e, 0x67,       /* LD A,67h */
    0x32, 0x23, 0x01, /* LD (0123h),A */
    0x76              /* HALT */
  };

  uint8_t *ram = g.ram + RAM_SIZE;

  memcpy(ram, program, sizeof(program));
  sound_reset(false);
  sound_line(1);
  assert(!sound.credit);
  sound_reset(true);
  sound.held = true;
  sound_line(2);
  assert(!sound.credit && !ram[0x123]);
  sound.held = false;
  sound_line(3);
  sound.held = true;
  sound_sync();
  assert(sound.cpu.halted && sound_read(NULL, 0x2123) == 0x67);
  sound_write(NULL, 0x2123, 0x42);
  sound_reset(false);
  assert(ram[0x123] == 0x42);

  /* A short bus release must run the uploaded program even when both
   * scanline boundaries see the bus held by the 68000.
   */

  sound_reset(true);
  sound_sync();
  sound_request(false, 100);
  assert(sound.cpu.cyc == 0);
  sound_request(true, 130);
  sound_request(false, 160);
  sound_request(true, 190);
  assert(ram[0x123] == 0x67);
  unsigned long elapsed = sound.cpu.cyc;

  sound_line(3);
  assert(sound.cpu.cyc == elapsed && sound.offset == 0);
  assert(sound_read(NULL, 0x4000) == 0);
  sound_reset(false);

  /* A guest-controlled prefix stream must not recurse or stall. */

  memset(ram, 0xdd, 8192);
  sound.held = false;
  sound_reset(true);
  sound_line(4);
  sound_sync();
  assert(sound.cpu.pc > 1 && sound.cpu.pc < 100);

  /* BIT 0,(HL) must not shift the bank latch on a read. */

  sound_reset(false);
  sound.bank = 0;
  sound.cpu.h = 0x60;
  ram[0] = 0xcb;
  ram[1] = 0x46;
  z80_step(&sound.cpu);
  assert(!sound.cpu.zf && sound.bank == 0);

  /* z80_step executes a NOP before accepting IM 0 RST 38h. */

  sound_reset(false);
  ram[0] = 0x00;
  sound.cpu.iff1 = true;
  z80_gen_int(&sound.cpu, 0xff);
  z80_step(&sound.cpu);
  assert(sound.cpu.pc == 0x38);
  assert(sound.cpu.cyc == 4 + 13);
  assert(sound.cpu.r == 2);

  /* OTDR pays five extra T-states only when it repeats. */

  sound_reset(false);
  ram[0] = 0xed;
  ram[1] = 0xbb;
  sound.cpu.b = 2;
  sound.cpu.h = 1;
  z80_step(&sound.cpu);
  assert(sound.cpu.pc == 0 && sound.cpu.b == 1);
  assert(sound.cpu.cyc == 21);
  z80_step(&sound.cpu);
  assert(sound.cpu.pc == 2 && sound.cpu.b == 0);
  assert(sound.cpu.cyc == 21 + 16);

  puts("PASS silent Z80 reset, bus grant, shared RAM and prefix bounds");
  puts("PASS Z80 BIT bank latch, IM 0 timing and refresh, OTDR timing");
  return 0;
}
