/****************************************************************************
 * apps/games/sega_genesis/src/genesis_musashi.c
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
 * @file genesis_musashi.c
 * @brief Connect Musashi to the Genesis bus, input, video and frame clock.
 *
 * play30() advances the CPU one scanline at a time. The VDP records visible
 * line state before raster interrupts can change it. Input is sampled at
 * the frame boundary, separately from the LCD refresh schedule. The sound
 * CPU runs silently for shared RAM communication.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <sys/time.h>

/* Shared Genesis 68000 adapter. No audio output. */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "m68k.h"
#include "genesis_musashi.h"
#include "genesis_launch.h"
#include "genesis_rom_bus.h"
#include "genesis_input.h"
#include "genesis_render.h"

#include <errno.h>
#include <stdio.h>
#include "m68kops.h"
#include "genesis_vdp.h"
#include <stdbool.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(GENESIS_USB_KEYBOARD) || defined(GENESIS_XBOX_EVENTS)
#include <nuttx/input/keyboard.h>
#endif
#ifdef GENESIS_XBOX
#include <nuttx/input/xbox-controller.h>
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define RAM_SIZE 65536u

/* Musashi finishes the current instruction even when it crosses HBlank. */

#define GENESIS_LINE_CYCLES 488u

/* NXDoom Xbox keyboard events or raw Xbox reports -> Genesis port 1.
 * Controller sampling happens once per emulated frame, not on every IO read.
 */

#define PAD_UP (1u << 0)
#define PAD_DOWN (1u << 1)
#define PAD_LEFT (1u << 2)
#define PAD_RIGHT (1u << 3)
#define PAD_A (1u << 4)
#define PAD_B (1u << 5)
#define PAD_C (1u << 6)
#define PAD_START (1u << 7)

#ifdef CONFIG_GAMES_SEGA_GENESIS_MIN20
#  define GENESIS_FLOOR 20
#else
#  define GENESIS_FLOOR 15
#endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct genesis_s
{
  const uint8_t *rom;
  size_t romlen;
  uint8_t *ram;
  uint32_t reads;
  uint32_t writes;
  uint32_t io_reads;
  uint32_t vdp_writes;
  uint32_t vdp_ctrl;
  uint32_t vdp_data;
  uint32_t unmapped;
  uint32_t first_vdp_pc;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct genesis_s g;
static bool pal;
static unsigned scanline_offset;
static int g_xbox_fd = -1;
#ifdef GENESIS_XBOX
static bool xbox_y;
#endif
static uint8_t g_buttons;
static uint8_t g_pad_data = 0x40u;
static uint8_t g_pad_ctrl = 0x40u;
static uint32_t g_pad_frame;
static uint32_t g_pad_reads;
#ifdef GENESIS_XBOX
#ifdef GENESIS_XBOX_EVENTS
static bool g_xbox_keyboard;
#endif
#endif

/****************************************************************************
 * Included Files
 ****************************************************************************/

/* The sound bus adapter uses the guest RAM and ROM state above. */

#include "genesis_sound.h"
#include <time.h>
#include <poll.h>
#include "genesis_pace.h"
#include "genesis_slice.h"
#include "genesis_profile.h"

/****************************************************************************
 * Public Data
 ****************************************************************************/

#ifdef CONFIG_GAMES_SEGA_GENESIS_PROFILE
struct genesis_profile_data genesis_metrics;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/**
 * @brief Allocate both Musashi tables in SDRAM once for all sessions.
 *
 * Musashi initializes both tables once. Keep their backing storage for
 * subsequent launches. One allocation is larger than either internal SRAM
 * heap, so it must come from SDRAM.
 */

static bool
prepare_tables(void)
{
  if (m68ki_instruction_jump_table != NULL)
    {
      return true;
    }

  size_t jumps = 0x10000u * sizeof(*m68ki_instruction_jump_table);
  size_t bytes = jumps + m68ki_cycle_rows * sizeof(*m68ki_cycles);
  uint8_t *block = malloc(bytes);

  if ((uintptr_t)block < 0xc0000000u ||
      (uintptr_t)block > 0xc2000000u - bytes)
    {
      free(block);
      return false;
    }

  m68ki_instruction_jump_table = (void *)block;
  m68ki_cycles = (void *)(block + jumps);
  return true;
}

#ifdef GENESIS_XBOX
#ifdef GENESIS_XBOX_EVENTS

/**
 * @brief Map an Xbox keyboard event to a button or a viewport change.
 *
 * Match xbox_keyboard_report() in the board's USB host driver. Normal
 * keys and special keycodes occupy separate namespaces.
 */

static void
xbox_event(const struct keyboard_event_s *event)
{
  uint8_t mask;

  if (event->type == KEYBOARD_PRESS || event->type == KEYBOARD_RELEASE)
    {
      switch (event->code)
        {
          case 27:
            mask = PAD_START;
            break;
          case '\n':
            mask = PAD_A;
            break;
          case ' ':
            mask = PAD_B;
            break;
          default:
            return;
        }
    }
  else if (event->type == KEYBOARD_SPECPRESS ||
           event->type == KEYBOARD_SPECREL)
    {
      switch (event->code)
        {
          case KEYCODE_UP:
            mask = PAD_UP;
            break;
          case KEYCODE_DOWN:
            mask = PAD_DOWN;
            break;
          case KEYCODE_LEFT:
            mask = PAD_LEFT;
            break;
          case KEYCODE_RIGHT:
            mask = PAD_RIGHT;
            break;
          case KEYCODE_LSHIFT:
            if (!xbox_y && event->type == KEYBOARD_SPECPRESS)
              {
                genesis_cycle_resolution();
              }

            xbox_y = event->type == KEYBOARD_SPECPRESS;
            return;
          case KEYCODE_LCTRL:
            mask = PAD_C;
            break;
          default:
            return;
        }
    }
  else
    {
      return;
    }

  if (event->type == KEYBOARD_PRESS || event->type == KEYBOARD_SPECPRESS)
    {
      g_buttons |= mask;
    }
  else
    {
      g_buttons &= (uint8_t)~mask;
    }
}
#endif

/**
 * @brief Clear latched buttons before falling back to the console.
 */

static void
xbox_lost(void)
{
  close(g_xbox_fd);
  g_xbox_fd = -1;
  g_buttons = 0;
  puts("Genesis: Xbox input lost; using NSH (Q to quit)");
}
#endif

/**
 * @brief Route the selected device to exactly one gameplay reader.
 * @return Keyboard descriptor, or -1 for Xbox or console input.
 */

static int
play_input_open(void)
{
  int fd;
  enum genesis_input_e input = genesis_input_open(&fd);

  g_xbox_fd = -1;
  if (input == GENESIS_HID)
    {
      return fd;
    }

#ifdef GENESIS_XBOX
  xbox_y = false;
  g_xbox_fd = fd;
#ifdef GENESIS_XBOX_EVENTS
  g_xbox_keyboard = input == GENESIS_PAD_EVENTS;
#endif
#endif
  return -1;
}

/**
 * @brief Update held buttons without blocking the emulated CPU.
 */

static void
xbox_poll(void)
{
#ifdef GENESIS_XBOX
  struct xbox_controller_buttonstate_s pad;
  ssize_t n;
  uint8_t buttons = 0;

  if (g_xbox_fd < 0)
    {
      return;
    }

#ifdef GENESIS_XBOX_EVENTS
  if (g_xbox_keyboard)
    {
      /* Bound queue processing so a burst cannot starve the emulator. */

      for (unsigned i = 0; i < 16; i++)
        {
          struct keyboard_event_s event;

          n = read(g_xbox_fd, &event, sizeof(event));
          if (n < 0 && (errno == EAGAIN || errno == EINTR))
            {
              return;
            }

          if (n != sizeof(event))
            {
              xbox_lost();
              return;
            }

          xbox_event(&event);
        }

      return;
    }

#endif
  n = read(g_xbox_fd, &pad, sizeof(pad));
  if (n < 0 && (errno == EAGAIN || errno == EINTR))
    {
      return;
    }

  if (n != sizeof(pad))
    {
      xbox_lost();
      return;
    }

  if (pad.dpad_up || pad.stick_left_y < -8000)
    {
      buttons |= PAD_UP;
    }

  if (pad.dpad_down || pad.stick_left_y > 8000)
    {
      buttons |= PAD_DOWN;
    }

  if (pad.dpad_left || pad.stick_left_x < -8000)
    {
      buttons |= PAD_LEFT;
    }

  if (pad.dpad_right || pad.stick_left_x > 8000)
    {
      buttons |= PAD_RIGHT;
    }

  if (pad.y && !xbox_y)
    {
      genesis_cycle_resolution();
    }

  xbox_y = pad.y;
  if (pad.a)
    {
      buttons |= PAD_A;
    }

  if (pad.b)
    {
      buttons |= PAD_B;
    }

  if (pad.x)
    {
      buttons |= PAD_C;
    }

  if (pad.start)
    {
      buttons |= PAD_START;
    }

  g_buttons = buttons;
#endif
}

#ifdef GENESIS_USB_KEYBOARD
struct usb_pad
{
  int fd;
  bool resize;
  uint8_t arrows;
  uint8_t keys;
};

/**
 * @brief Merge keyboard aliases without dropping keys held through another
 *     alias.
 * @return True when the player requests an exit.
 */

static bool
usb_poll(struct usb_pad *pad)
{
  /* Keep arrow and letter keys independent when both map to one button. */

  for (unsigned i = 0; i < 16; i++)
    {
      struct keyboard_event_s ev;
      uint8_t *state;
      uint8_t mask;
      ssize_t n = read(pad->fd, &ev, sizeof(ev));

      if (n < 0 && (errno == EAGAIN || errno == EINTR))
        {
          return false;
        }

      if (n != sizeof(ev))
        {
          close(pad->fd);
          pad->fd = -1;
          pad->arrows = pad->keys = g_buttons = 0;
          puts("Genesis: USB keyboard lost; using NSH (Q to quit)");
          return false;
        }

      if (ev.type == KEYBOARD_SPECPRESS || ev.type == KEYBOARD_SPECREL)
        {
          state = &pad->arrows;
          switch (ev.code)
            {
              case KEYCODE_UP:
                mask = PAD_UP;
                break;
              case KEYCODE_DOWN:
                mask = PAD_DOWN;
                break;
              case KEYCODE_LEFT:
                mask = PAD_LEFT;
                break;
              case KEYCODE_RIGHT:
                mask = PAD_RIGHT;
                break;
              case KEYCODE_ENTER:
                mask = PAD_START;
                break;
              default:
                continue;
            }
        }
      else if (ev.type == KEYBOARD_PRESS || ev.type == KEYBOARD_RELEASE)
        {
          state = &pad->keys;
          switch (ev.code)
            {
              case 'r':
              case 'R':
                if (!pad->resize && ev.type == KEYBOARD_PRESS)
                  {
                    genesis_cycle_resolution();
                  }

                pad->resize = ev.type == KEYBOARD_PRESS;
                continue;
              case 'w':
              case 'W':
                mask = PAD_UP;
                break;
              case 's':
              case 'S':
                mask = PAD_DOWN;
                break;
              case 'a':
              case 'A':
                mask = PAD_LEFT;
                break;
              case 'd':
              case 'D':
                mask = PAD_RIGHT;
                break;
              case 'z':
              case 'Z':
                mask = PAD_A;
                break;
              case 'x':
              case 'X':
                mask = PAD_B;
                break;
              case 'c':
              case 'C':
                mask = PAD_C;
                break;
              case '\n':
              case '\r':
                mask = PAD_START;
                break;
              case 27:
              case 'q':
              case 'Q':
                if (ev.type == KEYBOARD_PRESS)
                  {
                    return true;
                  }

                continue;
              default:
                continue;
            }
        }
      else
        {
          continue;
        }

      if (ev.type == KEYBOARD_PRESS || ev.type == KEYBOARD_SPECPRESS)
        {
          *state |= mask;
        }
      else
        {
          *state &= ~mask;
        }

      g_buttons = pad->keys | pad->arrows;
    }

  return false;
}
#endif

/**
 * @brief Encode active-low controller pins for the current TH selection.
 */

static uint8_t
pad_read(void)
{
  bool th = (g_pad_data & 0x40u) != 0u;
  uint8_t bits = th ? 0x3fu : 0x33u;

  /* TH=1: bit0 U,1 D,2 L,3 R,4 B,5 C.
   * TH=0: bit0 U,1 D,4 A,5 START; bits2/3 forced low.
   * Buttons are active-low.
   */

  if (g_buttons & PAD_UP)
    {
      bits &= (uint8_t)~0x01u;
    }

  if (g_buttons & PAD_DOWN)
    {
      bits &= (uint8_t)~0x02u;
    }

  if (th)
    {
      if (g_buttons & PAD_LEFT)
        {
          bits &= (uint8_t)~0x04u;
        }

      if (g_buttons & PAD_RIGHT)
        {
          bits &= (uint8_t)~0x08u;
        }

      if (g_buttons & PAD_B)
        {
          bits &= (uint8_t)~0x10u;
        }

      if (g_buttons & PAD_C)
        {
          bits &= (uint8_t)~0x20u;
        }
    }
  else
    {
      if (g_buttons & PAD_A)
        {
          bits &= (uint8_t)~0x10u;
        }

      if (g_buttons & PAD_START)
        {
          bits &= (uint8_t)~0x20u;
        }
    }

  g_pad_reads++;
  return (uint8_t)(0x80u | (th ? 0x40u : 0u) | bits);
}

/****************************************************************************
 * Name: is_vdp
 *
 * Description:
 *   Check the VDP port range on the 24-bit bus.
 ****************************************************************************/

static bool
is_vdp(uint32_t a)
{
  a &= 0x00ffffffu;
  return a >= 0xc00000u && a <= 0xc0001fu;
}

/****************************************************************************
 * Name: vdp_count_write
 *
 * Description:
 *   Record the first writer and count accesses by VDP port.
 ****************************************************************************/

static void
vdp_count_write(uint32_t a)
{
  if (!g.vdp_writes)
    {
      g.first_vdp_pc = m68k_get_reg(NULL, M68K_REG_PC);
    }

  g.vdp_writes++;

  switch (a & 0x1cu)
    {
      case 0x00:
        g.vdp_data++;
        break;

      case 0x04:
        g.vdp_ctrl++;
        break;
    }
}

/****************************************************************************
 * Name: vdp_write16
 *
 * Description:
 *   Route a bus word to the selected VDP port.
 ****************************************************************************/

static void
vdp_write16(uint32_t a, uint16_t value)
{
  vdp_count_write(a);

  switch (a & 0x1cu)
    {
      case 0x00:
        genesis_vdp_write_data(value);
        break;

      case 0x04:
        genesis_vdp_write_control(value);
        break;
    }
}

/**
 * @brief Approximate the horizontal counter and apply the PAL or NTSC line
 *     wrap.
 */

static uint16_t
genesis_hv(void)
{
  const struct genesis_vdp_s *v = genesis_vdp_state();
  unsigned y = v->scanline;
  unsigned h = (scanline_offset + (unsigned)m68k_cycles_run())
               % GENESIS_LINE_CYCLES;

  /* 224-line mode: PAL wraps through 00..02 before jumping to CA. */

  if (pal)
    {
      if (y >= 259u)
        {
          y -= 57u;
        }
    }
  else if (y > 234u)
    {
      y -= 6u;
    }

  if (v->reg[12] & 1u)
    {
      h = h * 211u / GENESIS_LINE_CYCLES;
      if (h > 0xb6u)
        {
          h += 45u;
        }
    }
  else
    {
      h = h * 171u / GENESIS_LINE_CYCLES;
      if (h > 0x93u)
        {
          h += 85u;
        }
    }

  return (uint16_t)((y << 8) | h);
}

/****************************************************************************
 * Name: vdp_read16
 *
 * Description:
 *   Read the selected VDP port or the raster counter.
 ****************************************************************************/

static uint16_t
vdp_read16(uint32_t a)
{
  switch (a & 0x1cu)
    {
      case 0x00:
        return genesis_vdp_read_data();

      case 0x04:
        return genesis_vdp_read_control() | (unsigned)pal;

      case 0x08:
        return genesis_hv();

      default:
        return 0xffff;
    }
}

/**
 * @brief Decode a byte read on the 24-bit guest bus.
 */

static unsigned
r8(uint32_t a)
{
  a &= 0xffffffu;
  if (a < g.romlen)
    {
      return genesis_rom8(g.rom, g.romlen, a);
    }

  if (a >= 0xff0000u)
    {
      return g.ram[a & 0xffffu];
    }

  if (a >= 0xa10000u && a <= 0xa1001fu)
    {
      g.io_reads++;
      if (a == 0xa10001u)
        {
          return pal ? 0xe0 : 0xa0; /* hardware version byte */
        }

      if (a == 0xa10003u)
        {
          return pad_read();
        }

      if (a == 0xa10009u)
        {
          return g_pad_ctrl;
        }

      return 0xff;
    }

  if ((a & 0xffc000u) == 0xa00000u)
    {
      if (!sound.active && sound.released)
        {
          sound_sync();
        }

      return g.ram[RAM_SIZE + (a & 0x1fffu)];
    }

  /* The 68000 can poll the same mirrored YM2612 status ports as the
   * Z80.  The silent chip is always ready, not an open bus (busy).
   */

  if ((a & 0xffe000u) == 0xa04000u)
    {
      return sound_read(NULL, (uint16_t)a);
    }

  if ((a & 0xfffffcu) == 0xc00008u)
    {
      return (genesis_hv() >> ((a & 1u) ? 0 : 8)) & 255u;
    }

  if ((a & 0xfffffcu) == 0xc00004u)
    {
      return (vdp_read16(a) >> ((a & 1u) ? 0 : 8)) & 255u;
    }

  if (a == 0xa11100u || a == 0xa11101u)
    {
      return 0;
    }

  if (a == 0xa11200u || a == 0xa11201u)
    {
      return 0;
    }

  g.unmapped++;
  return 0xff;
}

/**
 * @brief Route a byte write to RAM or a memory-mapped peripheral.
 */

static void
w8(uint32_t a, unsigned v)
{
  a &= 0xffffffu;
  if (a >= 0xff0000u)
    {
      g.ram[a & 0xffffu] = (uint8_t)v;
      return;
    }

  if (a == 0xa11200u)
    {
      sound_reset((v & 1u) != 0);
      return;
    }

  if (a == 0xa11100u)
    {
      sound_request((v & 1u) != 0,
                    scanline_offset + (unsigned)m68k_cycles_run());
      return;
    }

  if ((a & 0xffc000u) == 0xa00000u)
    {
      g.ram[RAM_SIZE + (a & 0x1fffu)] = (uint8_t)v;
      return;
    }

  if (a == 0xa10003u)
    {
      g_pad_data = (uint8_t)v;
      return;
    }

  if (a == 0xa10009u)
    {
      g_pad_ctrl = (uint8_t)v;
      return;
    }

  if (is_vdp(a))
    {
      vdp_count_write(a);

      /* TODO: implement correct 8-bit VDP port semantics. */

      return;
    }

  /* Ignore unused bus-control byte lanes and PSG writes. */

  if ((a >= 0xa00000u && a <= 0xa0ffffu)
      || (a >= 0xa10000u && a <= 0xa1001fu)
      || (a >= 0xa11100u && a <= 0xa11201u))
    {
      return;
    }

  g.unmapped++;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: m68k_read_memory_8
 *
 * Description:
 *   Read one byte through the Musashi bus interface.
 ****************************************************************************/

unsigned int
m68k_read_memory_8(unsigned int address)
{
  g.reads++;
  return r8(address);
}

/****************************************************************************
 * Name: m68k_read_memory_16
 *
 * Description:
 *   Read a word, using a single port access for aligned VDP reads.
 ****************************************************************************/

unsigned int
m68k_read_memory_16(unsigned int address)
{
  uint32_t a = address & 0xffffffu;

  g.reads++;
  if (a < g.romlen && (size_t)a + 1u < g.romlen)
    {
      return genesis_rom16(g.rom, g.romlen, a);
    }

  if (a >= 0xff0000u)
    {
      return ((unsigned)g.ram[a & 0xffffu] << 8) | g.ram[(a + 1u) & 0xffffu];
    }

  if (is_vdp(a) && !(a & 1u))
    {
      return vdp_read16(a);
    }

  return (r8(a) << 8) | r8(a + 1);
}

/****************************************************************************
 * Name: m68k_read_memory_32
 *
 * Description:
 *   Read a long word in guest byte order.
 ****************************************************************************/

unsigned int
m68k_read_memory_32(unsigned int address)
{
  uint32_t a = address & 0xffffffu;

  g.reads++;
  if (a < g.romlen && (size_t)a + 3u < g.romlen)
    {
      return genesis_rom32(g.rom, g.romlen, a);
    }

  if (a >= 0xff0000u)
    {
      return ((uint32_t)g.ram[a & 0xffffu] << 24)
             | ((uint32_t)g.ram[(a + 1u) & 0xffffu] << 16)
             | ((uint32_t)g.ram[(a + 2u) & 0xffffu] << 8)
             | g.ram[(a + 3u) & 0xffffu];
    }

  if (is_vdp(a) && !(a & 1u))
    {
      return ((uint32_t)vdp_read16(a) << 16) | vdp_read16(a + 2);
    }

  return ((uint32_t)r8(a) << 24) | ((uint32_t)r8(a + 1) << 16)
         | ((uint32_t)r8(a + 2) << 8) | r8(a + 3);
}

/****************************************************************************
 * Name: m68k_write_memory_8
 *
 * Description:
 *   Write a byte through the Musashi bus interface.
 ****************************************************************************/

void
m68k_write_memory_8(unsigned int address, unsigned int value)
{
  g.writes++;
  w8(address, value);
}

/****************************************************************************
 * Name: m68k_write_memory_16
 *
 * Description:
 *   Write a word to guest memory or a peripheral.
 ****************************************************************************/

void
m68k_write_memory_16(unsigned int address, unsigned int value)
{
  uint32_t a = address & 0xffffffu;

  g.writes++;

  if (a >= 0xff0000u)
    {
      g.ram[a & 0xffffu] = (uint8_t)(value >> 8);
      g.ram[(a + 1u) & 0xffffu] = (uint8_t)value;
      return;
    }

  if (is_vdp(a) && !(a & 1u))
    {
      vdp_write16(a, (uint16_t)value);
      return;
    }

  w8(a, value >> 8);
  w8(a + 1, value);
}

/****************************************************************************
 * Name: m68k_write_memory_32
 *
 * Description:
 *   Write a long word in guest bus order.
 ****************************************************************************/

void
m68k_write_memory_32(unsigned int address, unsigned int value)
{
  uint32_t a = address & 0xffffffu;

  g.writes++;

  if (a >= 0xff0000u)
    {
      g.ram[a & 0xffffu] = (uint8_t)(value >> 24);
      g.ram[(a + 1u) & 0xffffu] = (uint8_t)(value >> 16);
      g.ram[(a + 2u) & 0xffffu] = (uint8_t)(value >> 8);
      g.ram[(a + 3u) & 0xffffu] = (uint8_t)value;
      return;
    }

  if (is_vdp(a) && !(a & 1u))
    {
      vdp_write16(a, (uint16_t)(value >> 16));
      vdp_write16(a + 2, (uint16_t)value);
      return;
    }

  w8(a, value >> 24);
  w8(a + 1, value >> 16);
  w8(a + 2, value >> 8);
  w8(a + 3, value);
}

/* Some Musashi builds use disassembler read callbacks. */

unsigned int
m68k_read_disassembler_8(unsigned int a)
{
  return r8(a);
}

unsigned int
m68k_read_disassembler_16(unsigned int a)
{
  return (r8(a) << 8) | r8(a + 1);
}

unsigned int
m68k_read_disassembler_32(unsigned int a)
{
  return (r8(a) << 24) | (r8(a + 1) << 16) | (r8(a + 2) << 8) | r8(a + 3);
}

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/**
 * @brief Read one bus word for the VDP without issuing CPU port reads.
 */

static uint16_t
genesis_dma_read16(uint32_t a)
{
  /* DMA reads ROM or 68K RAM; unmapped sources return open bus. */

  a &= 0xffffffu;
  if (a + 1 < g.romlen)
    {
      return genesis_rom16(g.rom, g.romlen, a);
    }

  if (a >= 0xff0000u)
    {
      return ((uint16_t)g.ram[a & 0xffffu] << 8) | g.ram[(a + 1) & 0xffffu];
    }

  return 0xffffu;
}

/**
 * @brief Read monotonic time in microseconds without exposing a failed
 *     sample.
 */

static bool
now30(uint64_t *now)
{
  struct timespec t;

  if (clock_gettime(CLOCK_MONOTONIC, &t) < 0)
    {
      return false;
    }

  *now = (uint64_t)t.tv_sec * 1000000u + t.tv_nsec / 1000u;
  return true;
}

struct serial_pad
{
  uint8_t direction;
  uint8_t action;
  uint8_t hold;
};

/**
 * @brief Poll NSH and stretch single keystrokes over multiple guest frames.
 */

static bool
serial_input(struct serial_pad *pad)
{
  struct pollfd fd =
  {
    .fd = STDIN_FILENO,
    .events = POLLIN
  };

  int rc = poll(&fd, 1, 0);

  /* Serial is polled only when no Xbox controller is available. */

  if (rc < 0 && errno != EINTR && errno != EAGAIN)
    {
      return true;
    }

  if (rc > 0 && (fd.revents & (POLLHUP | POLLERR | POLLNVAL)))
    {
      return true;
    }

  if (rc > 0 && (fd.revents & POLLIN))
    {
      uint8_t key;
      ssize_t n = read(STDIN_FILENO, &key, 1);

      if (n == 0
          || (n < 0 && errno != EINTR && errno != EAGAIN
              && errno != EWOULDBLOCK))
        {
          return true;
        }

      if (n == 1)
        {
          if (key >= 'A' && key <= 'Z')
            {
              key += 'a' - 'A';
            }

          switch (key)
            {
              case 'r':
                genesis_cycle_resolution();
                break;
              case 'q':
                return true;
              case 'a':
                pad->direction = PAD_LEFT;
                break;
              case 'd':
                pad->direction = PAD_RIGHT;
                break;
              case 's':
                pad->direction = 0;
                break;
              case 'w':
                pad->action = PAD_UP;
                pad->hold = 6;
                break;
              case 'v':
                pad->action = PAD_DOWN;
                pad->hold = 6;
                break;
              case 'z':
                pad->action = PAD_A;
                pad->hold = 6;
                break;
              case 'x':
                pad->action = PAD_B;
                pad->hold = 6;
                break;
              case 'c':
                pad->action = PAD_C;
                pad->hold = 6;
                break;
              case 'p':
                pad->action = PAD_START;
                pad->hold = 5;
                break;
            }
        }
    }

  g_buttons = pad->direction;
  if (pad->hold)
    {
      pad->hold--;
      g_buttons |= pad->action;
    }

  return false;
}

/* Elapsed real time, independent of PAL/NTSC rate and dropped frames. */

struct start_hold
{
  uint64_t since;
  bool down;
};

/**
 * @brief Detect a continuous three-second Start hold using real time.
 * @param[in,out] hold Timing state local to this game session.
 * @param buttons Current controller bit mask.
 * @param now Monotonic time in microseconds.
 * @return True once the uninterrupted hold reaches the threshold.
 */

static bool
start_menu(struct start_hold *hold, unsigned buttons, uint64_t now)
{
  if (!(buttons & PAD_START))
    {
      hold->down = false;
      return false;
    }

  if (!hold->down)
    {
      hold->since = now;
      hold->down = true;
    }

  return now - hold->since >= 3000000u;
}

struct ready30
{
  struct genesis_pace clock;
  uint64_t ready;
  bool failed;
};

/**
 * @brief Wait for the LCD deadline.
 */

static void
present30(void *arg)
{
  struct ready30 *p = arg;
  uint64_t now;

  if (!now30(&now))
    {
      p->failed = true;
      return;
    }

  p->ready = now;
  genesis_phase(GP_WAIT);
  while (now < p->clock.deadline)
    {
      unsigned left = (unsigned)(p->clock.deadline - now);

      if (left > 1000)
        {
          usleep(left - 1000);
        }

      if (!now30(&now))
        {
          p->failed = true;
          return;
        }
    }

  genesis_phase(GP_OUTPUT);
}

/**
 * @brief Run scanline slices and present at a target rate of 30 frames per
 *     second.
 *
 * The guest advances at its own PAL or NTSC rate. Poll input at the frame
 * boundary and present only selected frames; never skip guest logic to catch
 * up with the LCD.
 * @param fb Framebuffer device path.
 * @return Zero on exit, GENESIS_RETURN_MENU on long Start, or one on
 *         failure.
 */

static int
play30(const char *fb)
{
  struct ready30 gate =
  {
    0
  };

#ifdef CONFIG_GAMES_SEGA_GENESIS_IDLE
  struct genesis_idle idle =
  {
    0
  };

#endif
  genesis_schedule(&gate.clock, pal ? 50 : 60, 30);
#ifdef CONFIG_GAMES_SEGA_GENESIS_PROFILE
  uint64_t started = 0;
  uint64_t skipped = 0;
  unsigned hits = 0;
#  ifdef CONFIG_GAMES_SEGA_GENESIS_IDLE
  uint32_t previous_cycles = 0;
#  endif
#  ifdef CONFIG_GAMES_SEGA_GENESIS_LIVE_STATS
  uint64_t last_report = 0;
#  endif
#endif
  struct serial_pad pad =
  {
    0
  };

  struct start_hold hold =
  {
    0
  };

  bool menu = false;
  unsigned line = 0;
  unsigned held = 0;
  unsigned late = 0;
  unsigned fail = 0;
  unsigned drawn = 0;
  uint32_t carry = 0;
#ifdef GENESIS_USB_KEYBOARD
  struct usb_pad usb =
  {
    .fd = play_input_open()
  };

  if (usb.fd >= 0)
    {
      puts(
          "Genesis USB keyboard: arrows/WASD move, Z/X/C actions, Enter "
          "start (hold 3s for game list), Esc/Q quit");
    }
  else
#else
  play_input_open();
#endif
  if (g_xbox_fd >= 0)
    {
      printf("Genesis Xbox: START to start, hold START 3s for game list\n");
    }
  else
    {
      puts("Genesis: P start, A/D move S stop W/V up/down Z/X/C actions Q "
           "quit");
    }

  const struct genesis_vdp_s *vdp = genesis_vdp_state();
  unsigned hcount = vdp->reg[10];
  bool capture = true; /* genesis_schedule starts with a presentation. */

  genesis_vdp_set_scanline(0);
  g_pad_frame = 0;
  if (!now30(&gate.clock.deadline))
    {
      goto clock_error;
    }

#ifdef CONFIG_GAMES_SEGA_GENESIS_PROFILE
  started = gate.clock.deadline;
#endif
  genesis_profile_start();
  for (; ; )
    {
      /* Charge instruction overrun to the new line. A full budget here
       * would accumulate drift until two scanlines were processed without
       * a CPU slice between them, dropping a pending horizontal IRQ.
       */

      scanline_offset = carry;
      int budget = (int)(GENESIS_LINE_CYCLES - carry);

      genesis_phase(GP_CPU);
#ifdef CONFIG_GAMES_SEGA_GENESIS_IDLE
      int cycles = genesis_execute_timed(budget, g.rom, g.romlen, &idle,
                                         &scanline_offset);
#else
      int cycles = m68k_execute(budget);
#endif
      genesis_phase(GP_VIDEO);
      if (cycles <= 0)
        {
          fail++;
          printf("M30 CPU stalled\n");
          goto out;
        }

      carry += (unsigned)cycles;
      while (carry >= GENESIS_LINE_CYCLES)
        {
          carry -= GENESIS_LINE_CYCLES;
          if (++line == (pal ? 313u : 262u))
            {
              line = 0;
            }

          /* Feedback can only change the rate at line 224. Predict once
           * per frame without advancing deadlines or moving IRQ edges.
           */

#ifndef GENESIS_FULL_CAPTURE
          if (line == 0)
            {
              capture = gate.clock.phase + gate.clock.rate >=
                        gate.clock.guest_hz;
            }

#endif
          sound_line(line);
          genesis_vdp_advance(line, capture);
          if (line < 224)
            {
              if (line == 0)
                {
                  hcount = vdp->reg[10];
                }

              if (hcount == 0)
                {
                  hcount = vdp->reg[10];

                  /* Musashi clears the level on interrupt acknowledge.
                   * Keep a masked request pending across scanlines until
                   * the previous handler returns and the CPU accepts it.
                   */

                  if (vdp->reg[0] & 0x10)
                    {
                      m68k_set_irq(4);
                    }
                }
              else
                {
                  hcount--;
                }
            }

          if (line == 224)
            {
              if (genesis_due(&gate.clock))
                {
                  genesis_phase(GP_RENDER);
                  gate.ready = 0;
                  if (genesis_render_paced(fb, present30, &gate) < 0)
                    {
                      fail++;
                      goto out;
                    }

                  if (!gate.failed && !gate.ready)
                    {
                      present30(&gate); /* direct CPU output */
                    }

                  if (gate.failed)
                    {
                      goto clock_error;
                    }

                  genesis_phase(GP_VIDEO);
                  drawn++;
#if defined(CONFIG_GAMES_SEGA_GENESIS_PROFILE) && defined(CONFIG_GAMES_SEGA_GENESIS_IDLE)

                  /* Extend the hot path's 32-bit cycle count at each draw. */

                  skipped += (uint32_t)(idle.cycles - previous_cycles);
                  previous_cycles = idle.cycles;
                  hits = idle.hits;
#endif
#ifdef CONFIG_GAMES_SEGA_GENESIS_ADAPTIVE
                  genesis_feedback(&gate.clock, gate.ready, GENESIS_FLOOR);
#endif
#ifdef CONFIG_GAMES_SEGA_GENESIS_LIVE_STATS
                  if (gate.ready - started >= last_report + 5000000)
                    {
                      last_report = gate.ready - started;
                      genesis_profile_report(last_report, g_pad_frame, drawn,
                                             gate.clock.rate, hits, skipped);
                    }

#endif
                  if (gate.ready > gate.clock.deadline)
                    {
                      late++;
                    }

                  if (gate.ready > gate.clock.deadline + 33334)
                    {
                      gate.clock.deadline = gate.ready;
                    }
                }

              if (genesis_vdp_irq_enabled())
                {
                  m68k_set_irq(6);
                  genesis_vdp_note_irq();
                }
            }
          else if (line == 225)
            {
              m68k_set_irq(0);
            }
          else if (line == 0)
            {
              ++g_pad_frame;
#ifdef GENESIS_USB_KEYBOARD
              if (usb.fd >= 0)
                {
                  if (usb_poll(&usb))
                    {
                      goto out;
                    }
                }
              else
#endif
              if (g_xbox_fd < 0)
                {
                  if (serial_input(&pad))
                    {
                      goto out;
                    }
                }
              else
                {
                  xbox_poll();
                }

              if (hold.down || (g_buttons & PAD_START))
                {
                  uint64_t now;

                  if (!now30(&now))
                    {
                      goto clock_error;
                    }

                  menu = start_menu(&hold, g_buttons, now);
                  if (menu)
                    {
                      goto out;
                    }
                }

              const unsigned quit = PAD_START | PAD_A | PAD_B | PAD_C;

              held = (g_buttons & quit) == quit ? held + 1 : 0;
              if (held >= 120)
                {
                  goto out;
                }
            }
        }
    }

clock_error:
  fail++;
  printf("M30 monotonic clock failed\n");
out:
#ifdef CONFIG_GAMES_SEGA_GENESIS_PROFILE
  if (drawn)
    {
      uint64_t end;

      genesis_phase(GP_VIDEO);
      if (now30(&end) && end > started)
        {
          genesis_profile_report(end - started, g_pad_frame, drawn,
                                 gate.clock.rate, hits, skipped);
        }
    }

#endif
  m68k_set_irq(0);
  genesis_scan_report();
  printf("M30 exit frame=%lu shown=%u errors=%u late=%u\n",
         (unsigned long)g_pad_frame, drawn, fail, late);
#ifdef GENESIS_USB_KEYBOARD
  if (usb.fd >= 0)
    {
      close(usb.fd);
    }

#endif
  if (g_xbox_fd >= 0)
    {
      close(g_xbox_fd);
      g_xbox_fd = -1;
    }

  if (menu)
    {
      return GENESIS_RETURN_MENU;
    }

  return fail ? 1 : 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: genesis_run
 *
 * Description:
 *   Run one cartridge with fresh guest RAM and reset CPU state.
 ****************************************************************************/

#ifdef GENESIS_HOT
GENESIS_HOT
#endif
int
genesis_run(const uint8_t *rom, size_t len, const char *fbdev)
{
  if (!rom || len < 512 || !fbdev || !genesis_active)
    {
      return 1;
    }

  pal = genesis_active->pal;
  memset(&sound, 0, sizeof(sound));
  memset(&g, 0, sizeof(g));
  genesis_rom_reset();
  g.rom = rom;
  g.romlen = len;
  g.ram = calloc(1, RAM_SIZE + 8192u);
  if (!g.ram)
    {
      printf("Genesis: RAM allocation failed\n");
      return 1;
    }

  if (!prepare_tables())
    {
      printf("Genesis: Musashi table allocation failed\n");
      free(g.ram);
      g.ram = NULL;
      return 1;
    }

  struct genesis_raster_s *raster = calloc(1, sizeof(*raster));

  if (!raster)
    {
      free(g.ram);
      g.ram = NULL;
      return 1;
    }

  genesis_vdp_reset(raster);
  genesis_vdp_set_scanline(0);
  genesis_vdp_set_dma_reader(genesis_dma_read16);
  m68k_init();
  m68k_set_cpu_type(M68K_CPU_TYPE_68000);
  g_pad_frame = g_pad_reads = 0;
  g_pad_data = g_pad_ctrl = 0x40;
  g_buttons = 0;
#ifdef GENESIS_FAST_DISPATCH
  genesis_dispatch_reset(len);
#endif
  scanline_offset = 0;
  m68k_pulse_reset();
  int result = play30(fbdev);
#ifdef GENESIS_FAST_DISPATCH
  genesis_dispatch_reset(0);
#endif
  genesis_vdp_detach();
  free(raster);
  free(g.ram);
  g.ram = NULL;
  g.rom = NULL;
  g.romlen = 0;
  return result;
}
