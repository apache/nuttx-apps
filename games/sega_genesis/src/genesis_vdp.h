/****************************************************************************
 * apps/games/sega_genesis/src/genesis_vdp.h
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
 * @file genesis_vdp.h
 * @brief Video display processor state and 68000 port interface.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_VDP_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_VDP_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>
#include <stdbool.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define GENESIS_VRAM_SIZE 65536

/****************************************************************************
 * Public Types
 ****************************************************************************/

/** @brief Display state sampled before the scanline interrupt. */

struct genesis_line_s
{
  uint8_t reg[24];
  int16_t horizontal[2];
  uint16_t column[40];
};

/** @brief Per-cartridge raster memory, outside permanent MCU BSS. */

struct genesis_raster_s
{
  struct genesis_line_s line[224];
  bool wide;
  bool changed;
  uint8_t bank[224];    /**< Row owning the last distinct CRAM snapshot. */
  uint16_t cram[224][64];
  uint16_t colors[256]; /**< LCD palette assembled from visible colors. */
  uint16_t slots[512];  /**< Nine-bit RGB to LCD index; 0xffff if unused. */
  uint16_t used;
};

/**
 * @brief Guest video memory, port latches and per-frame activity counters.
 */

struct genesis_vdp_s
{
  uint8_t vram[GENESIS_VRAM_SIZE];
  uint32_t tile_version[2048];     /**< Version of each 32-byte tile. */
  uint32_t tile_reset_serial;
  bool cram_dirty;
  uint16_t cram[64];               /**< Palette words in guest color format. */
  uint16_t vsram[40];              /**< Plane A and B vertical scroll. */
  uint8_t reg[24];

  uint16_t addr;
  uint8_t code;
  uint16_t address_latch;          /**< A15:A14 from control word two. */
  bool command_pending;
  uint16_t status;
  uint16_t read_buffer;
  bool dma_fill_pending;
  uint32_t dma_words;
  uint32_t dma_transfers;
  uint32_t dma_unsupported;
  uint32_t register_writes;
  uint32_t data_writes;
  uint16_t scanline;
  uint32_t frames;
  uint32_t vblank_entries;
  uint32_t irq_requests;
  uint32_t status_reads;
  struct genesis_raster_s *raster; /**< Borrowed during play only. */
  uint8_t line_backdrop[224];      /**< Six-bit backdrop index per line. */
  uint16_t line_vsram[224][2];     /**< Scroll by visible line and plane. */
};

/** @brief Read one guest word at the DMA source address. */

typedef uint16_t (*genesis_vdp_dma_read_t)(uint32_t address);

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/**
 * @brief Install the bus callback for 68000-to-VDP transfers.
 */

void genesis_vdp_set_dma_reader(genesis_vdp_dma_read_t reader);

/**
 * @brief Clear video state and invalidate decoded tiles from the previous
 *     cartridge.
 * @param raster Zeroed frame storage borrowed until genesis_vdp_detach().
 */

void genesis_vdp_reset(struct genesis_raster_s *raster);

/** @brief Detach the borrowed raster storage before freeing guest RAM. */

void genesis_vdp_detach(void);

/**
 * @brief Accept a register write or a command word. The first word takes
 *     effect immediately; a data access cancels the optional second word.
 */

void genesis_vdp_write_control(uint16_t value);

/**
 * @brief Write a word to the selected video memory or supply the DMA fill
 *     value.
 */

void genesis_vdp_write_data(uint16_t value);

/**
 * @brief Read status and cancel any partially written command.
 */

uint16_t genesis_vdp_read_control(void);

/**
 * @brief Read a word through the selected VDP data port.
 */

uint16_t genesis_vdp_read_data(void);

/**
 * @brief Get the live, read-only VDP state.
 * @return Borrowed storage shared with the CPU and renderer, not a snapshot.
 */

const struct genesis_vdp_s *genesis_vdp_state(void);

/**
 * @brief Print the current VDP register and transfer summary.
 */

void genesis_vdp_dump(void);

/**
 * @brief Report video memory contents for diagnostics.
 */

void genesis_vdp_dump_memory(void);

/**
 * @brief Report data port and DMA write statistics.
 */

void genesis_vdp_dump_write_diagnostics(void);

/**
 * @brief Update status and capture scrolling before raster interrupts.
 * @param line Zero-based guest scanline, including vertical blanking.
 */

void genesis_vdp_set_scanline(uint16_t line);

/**
 * @brief Always advance VDP timing; latch pixels only for scheduled frames.
 */

void genesis_vdp_advance(uint16_t line, bool capture);

/**
 * @brief Test the vertical interrupt enable bit.
 */

bool genesis_vdp_irq_enabled(void);

/**
 * @brief Count a vertical interrupt request issued by the CPU adapter.
 */

void genesis_vdp_note_irq(void);

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_VDP_H */
