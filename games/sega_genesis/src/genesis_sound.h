/****************************************************************************
 * apps/games/sega_genesis/src/genesis_sound.h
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
 * @file genesis_sound.h
 * @brief Silent Z80 execution for shared RAM and bus handshakes.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SOUND_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SOUND_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "../z80/z80.h"

/****************************************************************************
 * Public Data
 ****************************************************************************/

static struct
{
  z80 cpu;
  uint32_t bank;
  int credit;
  unsigned offset;
  unsigned pending;
  unsigned charged;
  bool released;
  bool held;
  bool active;
} sound;

/****************************************************************************
 * Public Inline Functions
 ****************************************************************************/

/** Read mirrored RAM, ready FM status or the banked 68000 window. */

static uint8_t
sound_read(void *ctx, uint16_t addr)
{
  (void)ctx;
  if (addr < 0x4000)
    {
      return g.ram[RAM_SIZE + (addr & 0x1fff)];
    }

  if (addr < 0x6000)
    {
      return 0;
    }

  if (addr >= 0x8000)
    {
      uint32_t a = sound.bank | (addr & 0x7fff);

      if (a < g.romlen)
        {
          return genesis_rom8(g.rom, g.romlen, a);
        }

      if (a >= 0xe00000)
        {
          return g.ram[a & 0xffff];
        }
    }

  return 0xff;
}

/** The bank latch shifts one bit per write. Audio output is discarded. */

static void
sound_write(void *ctx, uint16_t addr, uint8_t value)
{
  (void)ctx;
  if (addr < 0x4000)
    {
      g.ram[RAM_SIZE + (addr & 0x1fff)] = value;
    }
  else if ((addr & 0xff00) == 0x6000)
    {
      sound.bank = ((sound.bank >> 1) & 0x7f8000) | ((value & 1u) << 23);
    }
  else if (addr >= 0x8000 && sound.bank >= 0xe00000)
    {
      g.ram[(sound.bank | (addr & 0x7fff)) & 0xffff] = value;
    }
}

static uint8_t
sound_in(z80 *cpu, uint8_t port)
{
  (void)cpu;
  (void)port;
  return 0xff;
}

static void
sound_out(z80 *cpu, uint8_t port, uint8_t value)
{
  (void)cpu;
  (void)port;
  (void)value;
}

/** Reset CPU state without erasing the program uploaded by the 68000. */

static void
sound_reset(bool released)
{
  if (!released || !sound.released)
    {
      z80_init(&sound.cpu);
      sound.cpu.read_byte = sound_read;
      sound.cpu.write_byte = sound_write;
      sound.cpu.port_in = sound_in;
      sound.cpu.port_out = sound_out;
      sound.credit = 0;
      sound.active = false;
    }

  sound.released = released;
  sound.offset = 0;
  sound.pending = 0;
}

/** Consume only accrued clocks, carrying instruction overshoot forward. */

static void
sound_sync(void)
{
  sound.active = true;
  while (sound.credit > 0)
    {
      unsigned long before = sound.cpu.cyc;

      z80_step(&sound.cpu);
      unsigned elapsed = sound.cpu.cyc - before;

      sound.credit -= (int)(elapsed ? elapsed : 4) * 15;
    }
}

/** Detect repeated bus polls within a single scanline. A single handoff
 * uses normal line scheduling. Repeated grants can hide every Z80 timeslice
 * from that scheduler, so on the second request include the first window
 * and run the Z80 before the 68000 reads shared RAM again. Deduct those
 * cycles from the line budget to avoid executing the same time twice.
 */

static inline void
sound_request(bool held, unsigned offset)
{
  if (held == sound.held)
    {
      return;
    }

  if (offset > GENESIS_LINE_CYCLES)
    {
      offset = GENESIS_LINE_CYCLES;
    }

  if (held && sound.active && sound.released && sound.offset &&
      offset + 1 > sound.offset)
    {
      unsigned cycles = offset + 1 - sound.offset;

      if (!sound.pending && !sound.charged)
        {
          sound.pending = cycles;
        }
      else
        {
          cycles += sound.pending;
          sound.pending = 0;
          sound.charged += cycles;
          sound.credit += (int)cycles * 7;
          sound_sync();
        }
    }

  sound.held = held;
  sound.offset = held ? 0 : offset + 1;
}

/** Defer write-only drivers until shared RAM is read. Bound catch-up to
 * one frame. A bus grant freezes the Z80, not the shared RAM contents.
 */

static inline void
sound_line(unsigned line)
{
  if (line == 225)
    {
      sound.cpu.int_pending = false;
    }

  unsigned cycles = GENESIS_LINE_CYCLES - sound.charged;

  sound.charged = 0;
  sound.pending = 0;
  sound.offset = 0;
  if (!sound.released || sound.held)
    {
      return;
    }

  if (sound.credit < 900000)
    {
      sound.credit += (int)cycles * 7;
    }

  if (sound.active)
    {
      if (line == 224)
        {
          z80_gen_int(&sound.cpu, 0xff);
        }

      sound_sync();
    }
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_SOUND_H */
