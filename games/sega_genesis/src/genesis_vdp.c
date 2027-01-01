/****************************************************************************
 * apps/games/sega_genesis/src/genesis_vdp.c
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
 * @file genesis_vdp.c
 * @brief Emulate VDP ports, video memory transfers and scanline state.
 *
 * CPU writes and DMA transfers share the same VRAM. A pattern generation
 * counter lets the renderer reuse decoded tiles without reading untouched
 * patterns again.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_vdp.h"

#include <string.h>
#include <stdio.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Release build: remove high-volume VDP debug formatting and UART I/O. */

#ifdef GENESIS_VERBOSE_VDP
#  define vtrace(...) printf(__VA_ARGS__)
#else
/* Keep format checking without evaluating arguments in release builds. */

#  define vtrace(...) ((void)(0 ? printf(__VA_ARGS__) : 0))
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct genesis_vdp_s g_vdp;
static uint32_t g_tile_reset_serial;
static genesis_vdp_dma_read_t g_dma_reader;

/* V8.2 diagnostics: bounded output, no changes to emulation behavior. */

static uint32_t g_dbg_nonzero_vram;
static uint32_t g_dbg_nonzero_cram;
static uint32_t g_dbg_nonzero_vsram;
static uint32_t g_dbg_zero_data;
static uint32_t g_dbg_nonzero_data;
static uint32_t g_dbg_ignored_data;
static uint32_t g_dbg_reset_count;
static uint32_t g_dbg_dma_zero_words;
static uint32_t g_dbg_dma_nonzero_words;
static uint32_t g_dbg_data_samples;
static uint32_t g_dbg_control_samples;

/* Fill is distinct from CPU->VDP DMA and needs its own counters. */

static uint32_t g_dbg_fill_words;
static uint32_t g_dbg_fill_nonzero_bytes;
static uint32_t g_dbg_first_nonzero_logged;
static uint32_t g_dbg_first_nonzero_cram_logged;
static uint32_t g_dbg_first_nonzero_vsram_logged;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/**
 * @brief Invalidate the cached pattern containing a modified VRAM byte.
 */

static inline void
genesis_vram_touch(uint16_t address)
{
  ++g_vdp.tile_version[address >> 5];
}

/****************************************************************************
 * Name: dbg_vram_nonzero
 *
 * Description:
 *   Count nonzero VRAM bytes for transfer diagnostics.
 ****************************************************************************/

static unsigned
dbg_vram_nonzero(void)
{
  unsigned n = 0;

  for (unsigned i = 0; i < GENESIS_VRAM_SIZE; i++)
    {
      if (g_vdp.vram[i])
        {
          n++;
        }
    }

  return n;
}

/****************************************************************************
 * Name: dbg_cram_nonzero
 *
 * Description:
 *   Count nonzero palette entries for transfer diagnostics.
 ****************************************************************************/

static unsigned
dbg_cram_nonzero(void)
{
  unsigned n = 0;

  for (unsigned i = 0; i < 64; i++)
    {
      if (g_vdp.cram[i])
        {
          n++;
        }
    }

  return n;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: genesis_vdp_set_dma_reader
 *
 * Description:
 *   Install the guest bus reader used for DMA transfers.
 ****************************************************************************/

void
genesis_vdp_set_dma_reader(genesis_vdp_dma_read_t reader)
{
  g_dma_reader = reader;
}

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/**
 * @brief Decode the guest transfer length from the VDP registers.
 */

static uint32_t
dma_length(void)
{
  uint32_t n = (uint32_t)g_vdp.reg[19] | ((uint32_t)g_vdp.reg[20] << 8);

  return n ? n : 65536u;
}

/**
 * @brief Update transfer counters and register state after a DMA operation.
 */

static void
dma_finish(uint32_t count)
{
  g_vdp.dma_words += count;
  g_vdp.dma_transfers++;
  g_vdp.reg[19] = 0;
  g_vdp.reg[20] = 0;
}

/**
 * @brief Decode the DMA source mode and start or defer the requested
 *     transfer.
 */

static void
dma_start(void)
{
  uint32_t n = dma_length();
  uint8_t mode = g_vdp.reg[23] >> 6;
  uint32_t src = (uint32_t)g_vdp.reg[21] | ((uint32_t)g_vdp.reg[22] << 8)
                 | ((uint32_t)(g_vdp.reg[23] & 0x7f) << 16);
  uint32_t i;
  unsigned before_vram = 0;
  unsigned before_cram = 0;

  vtrace(
      "GENESIS V8.2 DMA BEGIN mode=%u len=%lu src_word=%06lX dst=%04X "
      "code=%02X inc=%u vram_nz=%u cram_nz=%u\n",
      (unsigned)mode, (unsigned long)n, (unsigned long)src,
      (unsigned)g_vdp.addr, (unsigned)g_vdp.code, (unsigned)g_vdp.reg[15],
      before_vram, before_cram);

  if (mode == 2)
    {
      vtrace(
          "GENESIS V8.4 DMA FILL armed length=%lu destination=%04X "
          "increment=%u\n",
          (unsigned long)n, (unsigned)g_vdp.addr, (unsigned)g_vdp.reg[15]);
      g_vdp.dma_fill_pending = true;
      return;
    }

  if (mode == 3 && (g_vdp.code & 0x0f) == 1)
    {
      for (i = 0; i < n; i++)
        {
          g_vdp.vram[g_vdp.addr] = g_vdp.vram[(uint16_t)src];
          genesis_vram_touch(g_vdp.addr);
          src = (uint16_t)(src + 1);
          g_vdp.addr += g_vdp.reg[15];
        }

      g_vdp.reg[21] = src & 0xff;
      g_vdp.reg[22] = (src >> 8) & 0xff;
      dma_finish(n);
      return;
    }

  if (mode <= 1 && g_dma_reader)
    {
      for (i = 0; i < n; i++)
        {
          uint16_t word = g_dma_reader((src << 1) & 0xffffffu);

          if (word)
            {
              g_dbg_dma_nonzero_words++;
            }
          else
            {
              g_dbg_dma_zero_words++;
            }

          if (i < 8u)
            {
              vtrace("GENESIS V8.2 DMA WORD[%lu] src=%06lX dst=%04X "
                     "val=%04X\n",
                     (unsigned long)i,
                     (unsigned long)((src << 1) & 0xffffffu),
                     (unsigned)g_vdp.addr, (unsigned)word);
            }

          uint16_t addr = g_vdp.addr;

          switch (g_vdp.code & 0x0f)
            {
              case 1:
                g_vdp.vram[addr] = word >> 8;
                g_vdp.vram[(uint16_t)(addr + 1)] = word;
                genesis_vram_touch(addr);
                genesis_vram_touch((uint16_t)(addr + 1));
                break;
              case 3:
                g_vdp.cram_dirty = true;
                g_vdp.cram[(addr >> 1) & 63] = word;
                break;
              case 5:
                if (((addr >> 1) & 63) < 40)
                  {
                    g_vdp.vsram[(addr >> 1) & 63] = word;
                  }
                break;
              default:
                g_vdp.dma_unsupported++;
                return;
            }

          src = (src + 1) & 0x7fffffu;
          g_vdp.addr += g_vdp.reg[15];
        }

      g_vdp.reg[21] = src & 0xff;
      g_vdp.reg[22] = (src >> 8) & 0xff;
      g_vdp.reg[23] = (g_vdp.reg[23] & 0x80) | ((src >> 16) & 0x7f);
      vtrace(
          "GENESIS V8.2 DMA END vram_nz=%u cram_nz=%u src_end=%06lX "
          "dst_end=%04X zero_words=%lu nonzero_words=%lu\n",
          dbg_vram_nonzero(), dbg_cram_nonzero(), (unsigned long)src,
          (unsigned)g_vdp.addr, (unsigned long)g_dbg_dma_zero_words,
          (unsigned long)g_dbg_dma_nonzero_words);
      dma_finish(n);
      return;
    }

  g_vdp.dma_unsupported++;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: genesis_vdp_reset
 *
 * Description:
 *   Reset the VDP and attach the raster buffer for this session.
 ****************************************************************************/

void
genesis_vdp_reset(struct genesis_raster_s *raster)
{
  vtrace("GENESIS V8.2 RESET #%lu before: vram_nz=%u cram_nz=%u "
         "datawrites=%lu\n",
         (unsigned long)++g_dbg_reset_count, dbg_vram_nonzero(),
         dbg_cram_nonzero(), (unsigned long)g_vdp.data_writes);
  memset(&g_vdp, 0, sizeof(g_vdp));
  g_vdp.raster = raster;
  g_vdp.tile_reset_serial = ++g_tile_reset_serial;
  g_vdp.reg[15] = 2;
  g_vdp.status = 0x3400;
}

/****************************************************************************
 * Name: genesis_vdp_detach
 *
 * Description:
 *   Release the reference to the session raster buffer.
 ****************************************************************************/

void
genesis_vdp_detach(void)
{
  g_vdp.raster = NULL;
}

/****************************************************************************
 * Name: genesis_vdp_write_control
 *
 * Description:
 *   Latch a command word or update a VDP register.
 ****************************************************************************/

void
genesis_vdp_write_control(uint16_t value)
{
  if (g_dbg_control_samples++ < 24u)
    {
      vtrace("GENESIS V8.2 CTRL[%lu] value=%04X pending=%u addr=%04X "
             "code=%02X\n",
             (unsigned long)(g_dbg_control_samples - 1), (unsigned)value,
             (unsigned)g_vdp.command_pending, (unsigned)g_vdp.addr,
             (unsigned)g_vdp.code);
    }

  if (!g_vdp.command_pending)
    {
      /* The first word takes effect even if the next access is data.
       * Auto-increment changes the live address, not the upper latch.
       */

      g_vdp.addr = g_vdp.address_latch | (value & 0x3fff);
      g_vdp.code = (g_vdp.code & 0x3c) | (value >> 14);
      if ((value & 0xc000) == 0x8000)
        {
          uint8_t reg = (value >> 8) & 0x1f;

          if (reg < 24)
            {
              g_vdp.reg[reg] = value & 0xff;
              g_vdp.register_writes++;
            }

          return;
        }

      g_vdp.command_pending = true;
      return;
    }

  g_vdp.command_pending = false;
  g_vdp.address_latch = (value & 3u) << 14;
  g_vdp.addr = g_vdp.address_latch | (g_vdp.addr & 0x3fff);
  g_vdp.code = (g_vdp.code & 3u) | ((value >> 2) & 0x3c);
  if ((g_vdp.code & 0x20) && (g_vdp.reg[1] & 0x10))
    {
      dma_start();
    }
}

/****************************************************************************
 * Name: genesis_vdp_write_data
 *
 * Description:
 *   Write the selected memory or supply the seed for a pending fill.
 ****************************************************************************/

void
genesis_vdp_write_data(uint16_t value)
{
  uint16_t addr = g_vdp.addr;

  g_vdp.data_writes++;
  if (value)
    {
      g_dbg_nonzero_data++;
    }
  else
    {
      g_dbg_zero_data++;
    }

  if (g_dbg_data_samples++ < 16u)
    {
      vtrace("GENESIS V8.2 DATA[%lu] val=%04X addr=%04X code=%02X inc=%u "
             "fill=%u\n",
             (unsigned long)(g_dbg_data_samples - 1), (unsigned)value,
             (unsigned)addr, (unsigned)g_vdp.code, (unsigned)g_vdp.reg[15],
             (unsigned)g_vdp.dma_fill_pending);
    }

  if (g_vdp.dma_fill_pending)
    {
      uint32_t i;
      uint32_t n = dma_length();

      /* Approximate MD DMA fill: first byte at address, then high byte
       * to successive VRAM locations. Not cycle-accurate.
       */

      g_vdp.vram[addr] = (uint8_t)value;
      genesis_vram_touch(addr);
      vtrace(
          "GENESIS V8.4 DMA FILL execute length=%lu seed=%04X start=%04X "
          "inc=%u\n",
          (unsigned long)n, (unsigned)value, (unsigned)addr,
          (unsigned)g_vdp.reg[15]);
      g_dbg_fill_words += n;
      if ((value & 0xffu) != 0u)
        {
          g_dbg_fill_nonzero_bytes++;
        }

      if ((value >> 8) != 0u)
        {
          g_dbg_fill_nonzero_bytes += n;
        }

      for (i = 0; i < n; i++)
        {
          g_vdp.vram[(uint16_t)(g_vdp.addr + 1)] = value >> 8;
          genesis_vram_touch((uint16_t)(g_vdp.addr + 1));
          g_vdp.addr += g_vdp.reg[15];
        }

      g_vdp.dma_fill_pending = false;
      vtrace("GENESIS V8.4 DMA FILL done end=%04X vram_nonzero=%u\n",
             (unsigned)g_vdp.addr, dbg_vram_nonzero());
      dma_finish(n);
      return;
    }

  switch (g_vdp.code & 0x0f)
    {
      case 0x01:

        /* VRAM write */

        if (value)
          {
            g_dbg_nonzero_vram++;
            if (!g_dbg_first_nonzero_logged++)
              {
                vtrace(
                    "GENESIS V8.4 FIRST VRAM DATA: addr=%04X value=%04X "
                    "code=%02X inc=%u\n",
                    (unsigned)addr, (unsigned)value, (unsigned)g_vdp.code,
                    (unsigned)g_vdp.reg[15]);
              }
          }

        g_vdp.vram[addr] = value >> 8;
        g_vdp.vram[(uint16_t)(addr + 1)] = value;
        genesis_vram_touch(addr);
        genesis_vram_touch((uint16_t)(addr + 1));
        break;

      case 0x03:

        /* CRAM write */

        if (value)
          {
            g_dbg_nonzero_cram++;
            if (!g_dbg_first_nonzero_cram_logged++)
              {
                vtrace(
                    "GENESIS V8.4 FIRST CRAM DATA: addr=%04X value=%04X "
                    "code=%02X\n",
                    (unsigned)addr, (unsigned)value, (unsigned)g_vdp.code);
              }
          }

        g_vdp.cram_dirty = true;
        g_vdp.cram[(addr >> 1) & 63] = value;
        break;

      case 0x05:

        /* VSRAM write */

        if (value)
          {
            g_dbg_nonzero_vsram++;
            if (!g_dbg_first_nonzero_vsram_logged++)
              {
                vtrace(
                    "GENESIS V8.4 FIRST VSRAM DATA: addr=%04X value=%04X "
                    "code=%02X\n",
                    (unsigned)addr, (unsigned)value, (unsigned)g_vdp.code);
              }
          }

        if (((addr >> 1) & 63) < 40)
          {
            g_vdp.vsram[(addr >> 1) & 63] = value;
          }
        break;
      default:
        g_dbg_ignored_data++;
        break;
    }

  g_vdp.addr += g_vdp.reg[15];
  g_vdp.command_pending = false;
}

/****************************************************************************
 * Name: genesis_vdp_read_control
 *
 * Description:
 *   Read status and cancel any partially latched command.
 ****************************************************************************/

uint16_t
genesis_vdp_read_control(void)
{
  g_vdp.command_pending = false;
  g_vdp.status_reads++;
  return g_vdp.status;
}

/****************************************************************************
 * Name: genesis_vdp_read_data
 *
 * Description:
 *   Read the selected memory and advance the data port address.
 ****************************************************************************/

uint16_t
genesis_vdp_read_data(void)
{
  uint16_t value = 0;

  switch (g_vdp.code & 0x0f)
    {
      case 0x00:

        /* VRAM read */

        value = ((uint16_t)g_vdp.vram[g_vdp.addr] << 8)
                | g_vdp.vram[(uint16_t)(g_vdp.addr + 1)];
        break;

      case 0x08:

        /* CRAM read */

        value = g_vdp.cram[(g_vdp.addr >> 1) & 63];
        break;

      case 0x04:

        /* VSRAM read */

        if (((g_vdp.addr >> 1) & 63) < 40)
          {
            value = g_vdp.vsram[(g_vdp.addr >> 1) & 63];
          }
        break;
    }

  g_vdp.addr += g_vdp.reg[15];
  g_vdp.command_pending = false;
  return value;
}

/****************************************************************************
 * Name: genesis_vdp_advance
 *
 * Description:
 *   Update blanking and optionally capture this line for rendering.
 ****************************************************************************/

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
void
genesis_vdp_advance(uint16_t line, bool capture)
{
  bool old_blank = (g_vdp.status & 0x0008u) != 0;
  bool new_blank = line >= 224u;

  g_vdp.scanline = line;

  /* Save plane offsets before later raster interrupts change them. */

  if (capture && !new_blank)
    {
      struct genesis_raster_s *frame = g_vdp.raster;
      struct genesis_line_s *row = &frame->line[line];

      memcpy(row->reg, g_vdp.reg, sizeof(row->reg));
      if (!line)
        {
          frame->wide = false;
          frame->changed = false;
        }

      unsigned bank = line ? frame->bank[line - 1] : 0;

      if (!line || (g_vdp.cram_dirty
                    && memcmp(frame->cram[bank], g_vdp.cram,
                              sizeof(g_vdp.cram)) != 0))
        {
          bank = line;
          memcpy(frame->cram[bank], g_vdp.cram, sizeof(g_vdp.cram));
          frame->changed |= line != 0;
        }

      frame->bank[line] = bank;
      g_vdp.cram_dirty = false;
      frame->wide |= (row->reg[12] & 1u) != 0;
      if (row->reg[11] & 4u)
        {
          memcpy(row->column, g_vdp.vsram, sizeof(row->column));
        }

      /* Preserve table contents too: VRAM may be rewritten before draw. */

      unsigned mode = row->reg[11] & 3u;
      unsigned slot = mode == 3 ? line : mode == 2 ? line & ~7u : 0;
      unsigned base = ((row->reg[13] & 63u) << 10) + 4u * slot;

      for (unsigned plane = 0; plane < 2; plane++)
        {
          unsigned addr = base + 2u * plane;
          int raw = ((g_vdp.vram[addr] & 7) << 8) | g_vdp.vram[addr + 1];

          row->horizontal[plane] = (raw ^ 0x400) - 0x400;
        }

      g_vdp.line_backdrop[line] = g_vdp.reg[7] & 0x3fu;
      g_vdp.line_vsram[line][0] = g_vdp.vsram[0];
      g_vdp.line_vsram[line][1] = g_vdp.vsram[1];
    }

  if (new_blank)
    {
      g_vdp.status |= 0x0008u;
    }
  else
    {
      g_vdp.status &= (uint16_t)~0x0008u;
    }

  if (!old_blank && new_blank)
    {
      g_vdp.vblank_entries++;
    }

  if (line == 0u)
    {
      g_vdp.frames++;
    }
}

/****************************************************************************
 * Name: genesis_vdp_set_scanline
 *
 * Description:
 *   Advance the VDP and capture visible scanline state.
 ****************************************************************************/

void
genesis_vdp_set_scanline(uint16_t line)
{
  genesis_vdp_advance(line, true);
}

/****************************************************************************
 * Name: genesis_vdp_irq_enabled
 *
 * Description:
 *   Check whether vertical interrupts are enabled.
 ****************************************************************************/

bool
genesis_vdp_irq_enabled(void)
{
  return (g_vdp.reg[1] & 0x20u) != 0u;
}

/****************************************************************************
 * Name: genesis_vdp_note_irq
 *
 * Description:
 *   Count a vertical interrupt request.
 ****************************************************************************/

void
genesis_vdp_note_irq(void)
{
  g_vdp.irq_requests++;
}

/****************************************************************************
 * Name: genesis_vdp_dump
 *
 * Description:
 *   Report VDP register and transfer statistics.
 ****************************************************************************/

void
genesis_vdp_dump(void)
{
  unsigned i;

  vtrace("GENESIS VDP registers:\n");
  for (i = 0; i < 24; i++)
    {
      vtrace("R%02u=%02X ", i, (unsigned)g_vdp.reg[i]);
      if ((i & 7u) == 7u)
        {
          vtrace("\n");
        }
    }

  vtrace(
      "GENESIS VDP: regwrites=%lu datawrites=%lu DMA=%lu words=%lu "
      "unsupported=%lu fill_pending=%u\n",
      (unsigned long)g_vdp.register_writes, (unsigned long)g_vdp.data_writes,
      (unsigned long)g_vdp.dma_transfers, (unsigned long)g_vdp.dma_words,
      (unsigned long)g_vdp.dma_unsupported,
      (unsigned)g_vdp.dma_fill_pending);
  vtrace(
      "GENESIS V7: frames=%lu scanline=%u vblank=%lu irq=%lu "
      "status_reads=%lu\n",
      (unsigned long)g_vdp.frames, (unsigned)g_vdp.scanline,
      (unsigned long)g_vdp.vblank_entries, (unsigned long)g_vdp.irq_requests,
      (unsigned long)g_vdp.status_reads);
  vtrace("GENESIS VDP: addr=%04X code=%02X status=%04X pending=%u\n",
         (unsigned)g_vdp.addr, (unsigned)g_vdp.code, (unsigned)g_vdp.status,
         (unsigned)g_vdp.command_pending);
}

/****************************************************************************
 * Name: genesis_vdp_state
 *
 * Description:
 *   Expose the current VDP state to the renderer.
 ****************************************************************************/

const struct genesis_vdp_s *
genesis_vdp_state(void)
{
  return &g_vdp;
}

/****************************************************************************
 * Name: genesis_vdp_dump_memory
 *
 * Description:
 *   Summarize tile patterns and plane entries in video memory.
 ****************************************************************************/

void
genesis_vdp_dump_memory(void)
{
  unsigned vram_nonzero = 0;
  unsigned cram_nonzero = 0;
  unsigned vsram_nonzero = 0;
  unsigned pattern_nonzero = 0;
  unsigned p;
  const uint32_t bases[2] =
  {
    ((uint32_t)(g_vdp.reg[4] & 7u) << 13) & 0xffffu,
    ((uint32_t)(g_vdp.reg[2] & 0x38u) << 10) & 0xffffu
  };

  const char *names[2] =
  {
    "B", "A"
  };

  for (unsigned i = 0; i < GENESIS_VRAM_SIZE; i++)
    {
      if (g_vdp.vram[i] != 0)
        {
          vram_nonzero++;
        }
    }

  for (unsigned i = 0; i < 64; i++)
    {
      if (g_vdp.cram[i] != 0)
        {
          cram_nonzero++;
        }
    }

  for (unsigned i = 0; i < 40; i++)
    {
      if (g_vdp.vsram[i] != 0)
        {
          vsram_nonzero++;
        }
    }

  /* Tile patterns occupy 32 bytes each. Count nonempty tiles in VRAM. */

  for (unsigned tile = 0; tile < 2048; tile++)
    {
      for (unsigned j = 0; j < 32; j++)
        {
          if (g_vdp.vram[tile * 32u + j] != 0)
            {
              pattern_nonzero++;
              break;
            }
        }
    }

  vtrace("GENESIS V8.1: VRAM nonzero=%u/65536 CRAM nonzero=%u/64 "
         "VSRAM nonzero=%u/40 patterns_nonzero=%u/2048\n",
         vram_nonzero, cram_nonzero, vsram_nonzero, pattern_nonzero);
  vtrace("GENESIS V8.1: CRAM first 16:");
  for (unsigned i = 0; i < 16; i++)
    {
      vtrace(" %04X", (unsigned)g_vdp.cram[i]);
    }

  vtrace("\n");

  for (p = 0; p < 2; p++)
    {
      unsigned nonzero_entries = 0;
      unsigned cols = 32u << (g_vdp.reg[16] & 3u);
      unsigned rows = 32u << ((g_vdp.reg[16] >> 4) & 3u);
      uint32_t base = bases[p];

      if (cols > 128u)
        {
          cols = 128u;
        }

      if (rows > 128u)
        {
          rows = 128u;
        }

      for (unsigned i = 0; i < cols * rows; i++)
        {
          uint32_t a = (base + 2u * i) & 0xffffu;
          uint16_t entry
              = ((uint16_t)g_vdp.vram[a] << 8)
                | g_vdp.vram[(a + 1u) & 0xffffu];
          if (entry != 0)
            {
              nonzero_entries++;
            }
        }

      vtrace("GENESIS V8.1: plane %s base=%04lX entries_nonzero=%u/%u "
             "first32:",
             names[p], (unsigned long)base, nonzero_entries, cols * rows);
      for (unsigned i = 0; i < 32; i++)
        {
          vtrace(" %02X", (unsigned)g_vdp.vram[(base + i) & 0xffffu]);
        }

      vtrace("\n");
    }
}

/****************************************************************************
 * Name: genesis_vdp_dump_write_diagnostics
 *
 * Description:
 *   Report port writes and DMA activity for the current diagnostic run.
 ****************************************************************************/

void
genesis_vdp_dump_write_diagnostics(void)
{
  vtrace(
      "GENESIS V8.2 SUMMARY: data_zero=%lu data_nonzero=%lu ignored=%lu "
      "vram_nonzero_writes=%lu cram_nonzero_writes=%lu "
      "vsram_nonzero_writes=%lu resets=%lu\n",
      (unsigned long)g_dbg_zero_data, (unsigned long)g_dbg_nonzero_data,
      (unsigned long)g_dbg_ignored_data, (unsigned long)g_dbg_nonzero_vram,
      (unsigned long)g_dbg_nonzero_cram, (unsigned long)g_dbg_nonzero_vsram,
      (unsigned long)g_dbg_reset_count);
  vtrace(
      "GENESIS V8.4 SUMMARY: dma_fill_words=%lu fill_nonzero_bytes=%lu "
      "first_nonzero_vram=%lu first_nonzero_cram=%lu "
      "first_nonzero_vsram=%lu\n",
      (unsigned long)g_dbg_fill_words,
      (unsigned long)g_dbg_fill_nonzero_bytes,
      (unsigned long)g_dbg_first_nonzero_logged,
      (unsigned long)g_dbg_first_nonzero_cram_logged,
      (unsigned long)g_dbg_first_nonzero_vsram_logged);
  vtrace(
      "GENESIS V8.2 SUMMARY: dma_zero_words=%lu dma_nonzero_words=%lu "
      "final_vram_nz=%u final_cram_nz=%u\n",
      (unsigned long)g_dbg_dma_zero_words,
      (unsigned long)g_dbg_dma_nonzero_words, dbg_vram_nonzero(),
      dbg_cram_nonzero());
}
