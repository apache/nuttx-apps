/****************************************************************************
 * apps/games/sega_genesis/tools/test_musashi.c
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
 * @file test_musashi.c
 * @brief Compare accelerated polling with
 *        instruction-by-instruction Musashi.
 */

/* Host regression: compare the Genesis scheduler with plain Musashi on
 * the same ROM polling loops. Link with the unmodified upstream core.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "m68k.h"
#include "genesis_slice.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static unsigned char rom[0xb000];
static unsigned value;
static unsigned reads;
static unsigned scanline_offset;
static struct genesis_idle idle;
static unsigned address = 0xffff03b0;
static unsigned status = 0x2704;
static size_t mapped = sizeof rom;

/****************************************************************************
 * Public Functions
 ****************************************************************************/

unsigned m68k_read_memory_8(unsigned a)
{
  if (a == 0xc00005 || a == 0xff03b1 || a == 0xff0223 || a == 0xffe007
      || a == 0xffe2ab)
    {
      reads++;
      return value;
    }

  return a < sizeof rom ? rom[a] : 0;
}

unsigned m68k_read_memory_16(unsigned a)
{
  if (a == 0xc00008)
    {
      /* H40 counter near the start of the line, before the wrap. */

      unsigned h = scanline_offset + (unsigned)m68k_cycles_run();

      return h * 211u / 488u;
    }

  return m68k_read_memory_8(a) * 256 + m68k_read_memory_8(a + 1);
}

unsigned m68k_read_memory_32(unsigned a)
{
  return m68k_read_memory_16(a) * 65536 + m68k_read_memory_16(a + 2);
}

void m68k_write_memory_8(unsigned a, unsigned v)
{
  (void)a;
  (void)v;
  assert(0);
}

void m68k_write_memory_16(unsigned a, unsigned v)
{
  m68k_write_memory_8(a, v);
}

void m68k_write_memory_32(unsigned a, unsigned v)
{
  m68k_write_memory_8(a, v);
}

static void run(unsigned pc, int budget, int fast, unsigned *state)
{
  m68k_set_reg(M68K_REG_PC, pc);
  m68k_set_reg(M68K_REG_SR, status);
  m68k_set_reg(M68K_REG_D0, 0);
  m68k_set_reg(M68K_REG_D1, 0);
  m68k_set_reg(M68K_REG_A3, address);
  reads = 0;
  scanline_offset = 6; /* Carry from the preceding line. */
  if (fast == 2)
    {
      state[0] = genesis_execute_timed(budget, rom, mapped, &idle,
                                       &scanline_offset);
    }
  else
    {
      state[0] = fast ? genesis_execute_slice(budget, rom, sizeof rom)
                      : m68k_execute(budget);
    }

  for (int r = M68K_REG_D0; r <= M68K_REG_SR; r++)
    {
      state[r + 1] = m68k_get_reg(NULL, r);
    }

  state[M68K_REG_SR + 2] = m68k_get_reg(NULL, M68K_REG_IR);
}

/**
 * @brief Compare execution without allowing any dropped reads or cycles.
 */

static void check_fallback(void)
{
  unsigned ref[M68K_REG_SR + 3] =
  {
    0
  };

  unsigned got[M68K_REG_SR + 3] =
  {
    0
  };

  struct genesis_idle before = idle;

  run(0x400, 488, 0, ref);
  unsigned full = reads;

  run(0x400, 488, 2, got);
  assert(memcmp(ref, got, sizeof ref) == 0);
  assert(reads == full);
  assert(before.hits == idle.hits && before.cycles == idle.cycles);
}

/**
 * @brief Resume after a RAM change without reseeding PC or flags.
 */

static void check_resume(unsigned exit_offset, unsigned waiting,
                         unsigned ready)
{
  unsigned ref[M68K_REG_SR + 3] =
  {
    0
  };

  unsigned got[M68K_REG_SR + 3] =
  {
    0
  };

  value = waiting;
  run(0x400, 488, 0, ref);
  value = ready;
  int cycles = m68k_execute(488);
  unsigned pc = m68k_get_reg(NULL, M68K_REG_PC);
  unsigned sr = m68k_get_reg(NULL, M68K_REG_SR);

  value = waiting;
  run(0x400, 488, 2, got);
  assert(memcmp(ref, got, sizeof ref) == 0);
  value = ready;
  struct genesis_idle before = idle;

  assert(genesis_execute_tracked(488, rom, mapped, &idle) == cycles);
  assert(m68k_get_reg(NULL, M68K_REG_PC) == pc
         && pc == 0x400 + exit_offset);
  assert(m68k_get_reg(NULL, M68K_REG_SR) == sr);
  assert(before.hits == idle.hits && before.cycles == idle.cycles);
}

/**
 * @brief Compare both entry points and all slice tails with stock Musashi.
 */

static void check_poll(unsigned len, unsigned pair, unsigned mask,
                       unsigned waiting)
{
  for (unsigned start = 0x400; start <= 0x400 + len; start += len)
    {
      for (value = 0; value <= mask; value += mask)
        {
          for (int n = 1; n <= 512; n++)
            {
              unsigned ref[M68K_REG_SR + 3] =
              {
                0
              };

              unsigned got[M68K_REG_SR + 3] =
              {
                0
              };

              run(start, n, 0, ref);
              unsigned full = reads;
              struct genesis_idle before = idle;

              run(start, n, 2, got);
              assert(memcmp(ref, got, sizeof ref) == 0);
              assert(idle.hits - before.hits == (reads < full));
              assert(idle.cycles - before.cycles == (full - reads) * pair);
              if (n == 1 && start == 0x400)
                {
                  assert(ref[0] == pair - 10);
                }

              if (n == 488 && value == waiting)
                {
                  assert(reads < full);
                }
            }
        }
    }

  check_resume(len + 2, waiting, waiting ^ mask);
}

/**
 * @brief Check the beam position after exiting at either poll entry.
 */

static void check_hv_exit(void)
{
  /* TST.W (A3); BEQ.S back; MOVE.W $c00008,D0; BRA.S self. */

  const unsigned char code[] =
  {
    0x4a, 0x53, 0x67, 0xfc, 0x30, 0x39, 0, 0xc0, 0, 8, 0x60, 0xfe
  };

  memcpy(rom + 0x400, code, sizeof code);
  address = 0xff03b0;
  value = 1;
  for (int i = 0; i < 3; i++)
    {
      unsigned ref[M68K_REG_SR + 3] =
      {
        0
      };

      unsigned got[M68K_REG_SR + 3] =
      {
        0
      };

      unsigned pc = i == 0 ? 0x400 : 0x402;

      status
          = i == 2 ? 0x2704 : 0x2700; /* Take the initial BEQ only last. */
      run(pc, 482, 0, ref);
      run(pc, 482, 2, got);
      assert(ref[M68K_REG_D0 + 1] != 0);
      assert(got[M68K_REG_D0 + 1] == ref[M68K_REG_D0 + 1]);
      assert(memcmp(ref, got, sizeof ref) == 0);
    }
}

static void check_btst(void)
{
  /* BTST #7,(A3) / absolute short / absolute long, then Bcc.S back. */

  const unsigned char code[][12] =
  {
    { 8, 0x13, 0, 7, 0x67, 0xfa, 0x60, 0xfe },
    { 8, 0x38, 0, 7, 0xe0, 7, 0x67, 0xf8, 0x60, 0xfe },
    { 8, 0x39, 0, 7, 0, 0xff, 3, 0xb1, 0x67, 0xf6, 0x60, 0xfe }
  };

  address = 0xff03b1;
  for (unsigned i = 0; i < 3; i++)
    {
      unsigned len = 4 + 2 * i;

      memcpy(rom + 0x400, code[i], sizeof code[i]);

      /* Preserve X, N, V and C. Start the branch with Z set for BEQ. */

      status = 0x271f;
      check_poll(len, 22 + 4 * i, 0x80, 0);
      rom[0x400 + len] = 0x66;
      status = 0x271b;
      check_poll(len, 22 + 4 * i, 0x80, 0x80);
    }

  value = 0;
  memcpy(rom + 0x400, code[2], sizeof code[2]);
  rom[0x405] = 0xc0;
  rom[0x406] = 0;
  rom[0x407] = 5; /* VDP status byte. */
  check_fallback();
  memcpy(rom + 0x400, code[0], sizeof code[0]);
  address = 0xc00005;
  check_fallback();
  address = 0xff03b1;
  rom[0x401] = 0x1b; /* (A3)+ */
  check_fallback();
  rom[0x401] = 0x23; /* -(A3) */
  check_fallback();
}

int main(void)
{
  const unsigned pc[] =
  {
    0x200, 0x300, 0x808, 0x1000, 0x1810
  };

  const unsigned char code[][8] =
  {
    { 0xb2, 0x79, 0, 255, 3, 176, 103, 248 },
    { 0xb0, 0x79, 0, 255, 3, 176, 103, 248 },
    { 0x4a, 0x79, 0, 255, 2, 34, 102, 248 },
    { 0xb0, 0x78, 0xe0, 6, 0x67, 0xfa },
    { 0xb0, 0x78, 0xe2, 0xaa, 0x66, 0xfa }
  };

  m68k_init();
  m68k_set_cpu_type(M68K_CPU_TYPE_68000);
  m68k_pulse_reset();
  m68k_execute(
      1); /* Consume reset cycles before testing instruction budgets. */
  for (unsigned i = 0; i < 5; i++)
    {
      memcpy(rom + pc[i], code[i], 8);
      unsigned end = pc[i] + (i < 3 ? 8 : 6);

      rom[end] = 0x60;
      rom[end + 1] = 0xfe; /* BRA.S to self on exit */
      assert(genesis_poll_size(rom, sizeof rom, pc[i]));
      for (value = 0; value <= 1; value++)
        {
          for (int n = 1; n <= 512; n++)
            {
              unsigned ref[M68K_REG_SR + 3] =
              {
                0
              };

              unsigned got[M68K_REG_SR + 3] =
              {
                0
              };

              run(pc[i], n, 0, ref);
              unsigned full = reads;

              run(pc[i], n, 1, got);
              assert(memcmp(ref, got, sizeof ref) == 0);
              if (n == 488 && full > 2)
                {
                  assert(reads < full);
                }
            }
        }
    }

  /* TST.W (A3); BEQ.S back; BRA.S self on exit. */

  const unsigned char indirect[] =
  {
    0x4a, 0x53, 0x67, 0xfc, 0x60, 0xfe
  };

  memcpy(rom + 0x400, indirect, sizeof indirect);
  check_poll(2, 18, 1, 0);
  value = 0;
  status = 0xa704; /* T1 set, even when the host disables trace traps. */
  check_fallback();
  status = 0x2704;
  mapped = 0x403; /* Branch crosses the mapped boundary. */
  check_fallback();
  mapped = sizeof rom;
  status = 0x2700; /* Enter BEQ directly with Z clear. */
  unsigned exits[M68K_REG_SR + 3] =
  {
    0
  };

  unsigned direct[M68K_REG_SR + 3] =
  {
    0
  };

  run(0x402, 488, 0, exits);
  run(0x402, 488, 2, direct);
  assert(memcmp(exits, direct, sizeof exits) == 0 && reads == 0);
  status = 0x2704;
  address = 0xffc00004; /* VDP status. */
  check_fallback();
  address = 0xff03b1; /* Unaligned word. */
  check_fallback();
  address = 0xff03b0;
  rom[0x401] = 0x5b; /* TST.W (A3)+ changes the address every pass. */
  check_fallback();
  rom[0x400] = 0xb0; /* CMP.B (A3),D0; BNE.S back */
  rom[0x401] = 0x13;
  rom[0x402] = 0x66;
  address = 0xff03b1;
  value = 1;
  unsigned ref[M68K_REG_SR + 3] =
  {
    0
  };

  unsigned got[M68K_REG_SR + 3] =
  {
    0
  };

  run(0x400, 488, 0, ref);
  unsigned full = reads;

  run(0x400, 488, 2, got);
  assert(memcmp(ref, got, sizeof ref) == 0 && reads < full);
  value = 0;
  check_fallback();
  check_btst();
  check_hv_exit();
  puts("PASS Musashi registers, flags and cycles for polling and exit");
}
