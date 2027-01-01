/****************************************************************************
 * apps/games/sega_genesis/tools/test_raster.c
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
 * @file test_raster.c
 * @brief Drive VDP ports across raster splits without a cartridge.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdarg.h>
#include "genesis_render.c"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct genesis_raster_s raster;

static const struct genesis_resolution native =
{
  320, 224
};
const struct genesis_resolution *genesis_resolution = &native;
static uint8_t lcd[224][320];
static unsigned count;

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int __wrap_ioctl(int fd, unsigned long op, ...)
{
  (void)fd;
  va_list args;

  va_start(args, op);
  void *p = (void *)va_arg(args, unsigned long);

  va_end(args);
  if (op == FBIOGET_VIDEOINFO)
    {
      *(struct fb_videoinfo_s *)p = (struct fb_videoinfo_s)
      {
        320, 224
      };
    }
  else if (op == FBIOGET_PLANEINFO)
    {
      *(struct fb_planeinfo_s *)p = (struct fb_planeinfo_s)
      {
        320, 8, sizeof(lcd), lcd
      };
    }
  else
    {
      assert(op == FBIOPUT_CMAP);
      const struct fb_cmap_s *map = p;

      assert(map->len <= 256);
      count = map->len;
      assert(map->red[0] == 255 && map->blue[0] == 0);
      assert(map->red[1] == 0 && map->blue[1] == 255);
    }

  return 0;
}

static uint16_t dma_word(uint32_t address)
{
  assert(address == 0);
  return 0xe00;
}

/**
 * @brief Exercise actual index remapping and LCD palette upload.
 */

static void check_display(void)
{
  genesis_vdp_reset(&raster);
  genesis_vdp_set_dma_reader(dma_word);
  genesis_vdp_write_control(0x8150);
  genesis_vdp_write_control(0x8701);
  genesis_vdp_write_control(0xc002);
  genesis_vdp_write_control(0);
  genesis_vdp_write_data(0x00e);
  for (unsigned y = 0; y < 224; y++)
    {
      if (y == 100)
        {
          genesis_vdp_write_control(0x8c01);
          genesis_vdp_write_control(0x9301);
          genesis_vdp_write_control(0xc002);
          genesis_vdp_write_control(0x80);
        }

      genesis_vdp_set_scanline(y);
    }

  genesis_vdp_set_scanline(224);
  assert(genesis_render_snapshot("/dev/null") == 0);
  assert(count == 2);
  for (unsigned y = 0; y < 224; y++)
    {
      for (unsigned x = 0; x < 320; x++)
        {
          assert(lcd[y][x] == (y >= 100));
        }
    }

  genesis_render_close();
  genesis_vdp_detach();
  printf(
      "PASS mixed widths, DMA palette split, all LCD indices, %zu bytes\n",
      sizeof(raster));
}

/**
 * @brief Data accesses can follow just the first word of a command.
 */

static void check_short_commands(void)
{
  genesis_vdp_reset(&raster);
  const struct genesis_vdp_s *v = genesis_vdp_state();

  genesis_vdp_write_control(0x8104);
  genesis_vdp_write_control(0x7ffe);
  genesis_vdp_write_control(3);
  genesis_vdp_write_data(0x1234); /* Auto-increment wraps the address. */
  genesis_vdp_write_control(0xc004);
  genesis_vdp_write_data(0x0e42);
  assert(v->cram[2] == 0x0e42 && !v->command_pending);
  genesis_vdp_write_control(0x4004);
  genesis_vdp_write_data(0x8291);
  assert(v->cram[2] == 0x0e42);
  assert(v->vram[0xc004] == 0x82 && v->vram[0xc005] == 0x91);
  genesis_vdp_write_control(0x0004);
  assert(genesis_vdp_read_data() == 0x8291);
  genesis_vdp_write_control(0x0000);
  genesis_vdp_write_control(0x0020);
  genesis_vdp_write_control(0x0004);
  assert(genesis_vdp_read_data() == 0x0e42);
}

int main(void)
{
  check_short_commands();
  genesis_vdp_reset(&raster);
  const struct genesis_vdp_s *v = genesis_vdp_state();

  genesis_vdp_write_control(0x8140);
  genesis_vdp_write_control(0x9101);
  genesis_vdp_write_control(0x8b04);
  genesis_vdp_write_control(0x4000);
  genesis_vdp_write_control(0);
  genesis_vdp_write_data(0x7ff);
  genesis_vdp_write_control(0x4004);
  genesis_vdp_write_control(0x10);
  genesis_vdp_write_data(17);
  genesis_vdp_set_scanline(0);
  genesis_vdp_write_control(0x9100);
  genesis_vdp_write_control(0x4000);
  genesis_vdp_write_control(0);
  genesis_vdp_write_data(9);
  genesis_vdp_set_scanline(1);
  assert(window_active(v, 0, 0, 0) && !window_active(v, 0, 1, 0));
  assert(hscroll(v, 0, 0) == -1 && hscroll(v, 0, 1) == 9);
  assert(raster.line[0].column[2] == 17);
  genesis_vdp_write_control(0xc002);
  genesis_vdp_write_control(0);
  genesis_vdp_write_data(0x00e);
  genesis_vdp_set_scanline(2);
  genesis_vdp_write_control(0xc002);
  genesis_vdp_write_control(0);
  genesis_vdp_write_data(0xe00);
  genesis_vdp_set_scanline(3);
  genesis_vdp_set_scanline(4);
  genesis_vdp_set_scanline(224);
  palette_begin(&raster);
  uint8_t pixels[] =
  {
    1, 1, 1
  };

  for (unsigned y = 2; y <= 4; y++)
    {
      palette_row(&raster, y, &pixels[y - 2], 1);
    }

  assert(pixels[0] != pixels[1] && pixels[1] == pixels[2]);
  assert(raster.colors[pixels[0]] == 0x00e);
  assert(raster.colors[pixels[1]] == 0xe00);
  for (unsigned i = 0; i < 512; i++)
    {
      uint16_t color = ((i & 7) << 1) | ((i & 56) << 2) | ((i & 448) << 3);
      unsigned slot = palette_slot(&raster, color);

      assert(slot < 256 && palette_slot(&raster, color) == slot);
      if (i < 252)
        {
          assert(raster.colors[slot] == color);
        }
    }

  assert(raster.used == 256);
  unsigned entries = v->vblank_entries;
  unsigned frames = v->frames;

  raster.line[1].reg[7] = 0x55;
  for (unsigned y = 0; y < 262; y++)
    {
      genesis_vdp_advance(y, false);
      assert(v->scanline == y && !!(v->status & 8) == (y >= 224));
    }

  assert(v->frames == frames + 1 && v->vblank_entries == entries + 1);
  assert(raster.line[1].reg[7] == 0x55);
  genesis_vdp_advance(0, true);
  genesis_vdp_advance(1, true);
  assert(raster.line[1].reg[7] == v->reg[7]);
  check_display();
  puts("PASS CRAM split, reuse and L8 saturation");
  puts("PASS raster window, scroll table and column latches");
}
