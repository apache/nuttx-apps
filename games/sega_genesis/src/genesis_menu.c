/****************************************************************************
 * apps/games/sega_genesis/src/genesis_menu.c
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
 * @file genesis_menu.c
 * @brief Paged LCD and serial game browser with keyboard and Xbox input.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "genesis_launch.h"

#include "genesis_input.h"
#ifdef GENESIS_XBOX
#include <nuttx/input/xbox-controller.h>
#endif
#if defined(GENESIS_USB_KEYBOARD) || defined(GENESIS_XBOX_EVENTS)
#define MENU_EVENTS
#endif
#ifdef MENU_EVENTS
#include <nuttx/input/keyboard.h>
#endif

#if defined(CONFIG_NXFONT_MONO5X8) && defined(CONFIG_FB_CMAP)
#include <nuttx/video/fb.h>
#include <nuttx/nx/nxfonts.h>
#ifdef CONFIG_ARCH_DCACHE
#include <nuttx/cache.h>
#endif
#endif

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ROWS 14
#define HELP                                                                   \
  "W/S move  A/D page  Number + Enter to play  R (Xbox Y) resolution  Q quit"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct controller
{
  int fd;
  enum genesis_input_e input;
  bool suppress_start;
  unsigned held;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/**
 * @brief Show controls for the device selected on entry to the browser.
 */

static const char *
connect_input(struct controller *dev)
{
  dev->input = genesis_input_open(&dev->fd);
  if (dev->input == GENESIS_PAD_EVENTS || dev->input == GENESIS_PAD_RAW)
    {
      return "Xbox: D-pad move/page   A or Start play   B cancel";
    }

  if (dev->input == GENESIS_HID)
    {
      return "USB: Arrows move/page   Enter or Z play   Esc cancel";
    }

  return "NSH console";
}

/**
 * @brief Translate one controller report into a menu command.
 *
 * Translate to console commands. Zero means idle, -1 means unplugged.
 * @param[in,out] dev Controller descriptor and edge detection state.
 * @return A command character, zero when idle, or -1 on disconnect.
 */

static int
controller_key(struct controller *dev)
{
#ifdef MENU_EVENTS
  if (dev->input != GENESIS_PAD_RAW)
    {
      struct keyboard_event_s e;
      ssize_t n = read(dev->fd, &e, sizeof(e));

      if (n < 0 && (errno == EAGAIN || errno == EINTR))
        {
          return 0;
        }

      if (n != sizeof(e))
        {
          return -1;
        }

      bool xbox = dev->input == GENESIS_PAD_EVENTS;
      bool normal = e.type == KEYBOARD_PRESS || e.type == KEYBOARD_RELEASE;
      bool special = e.type == KEYBOARD_SPECPRESS ||
                     e.type == KEYBOARD_SPECREL;
      bool start = xbox ? normal && e.code == 27 :
                   (normal && (e.code == '\r' || e.code == '\n')) ||
                   (special && e.code == KEYCODE_ENTER);
      bool resize = xbox ? special && e.code == KEYCODE_LSHIFT :
                    normal && (e.code == 'r' || e.code == 'R');

      if (start && dev->suppress_start)
        {
          if (e.type == KEYBOARD_RELEASE || e.type == KEYBOARD_SPECREL)
            {
              dev->suppress_start = false;
            }

          return 0;
        }

      if (resize)
        {
          bool was = (dev->held & 1u) != 0;

          dev->held = e.type == KEYBOARD_PRESS ||
                      e.type == KEYBOARD_SPECPRESS;
          return dev->held && !was ? 'r' : 0;
        }

      if (e.type == KEYBOARD_SPECPRESS)
        {
          switch (e.code)
            {
              case KEYCODE_UP:
                return 'w';
              case KEYCODE_DOWN:
                return 's';
              case KEYCODE_LEFT:
                return 'a';
              case KEYCODE_RIGHT:
                return 'd';
              case KEYCODE_ENTER:
                return '\n';
              default:
                return 0;
            }
        }

      if (e.type != KEYBOARD_PRESS)
        {
          return 0;
        }

      if (xbox && e.code == 27)
        {
          return '\n'; /* Start */
        }

      if (xbox && (e.code == ' ' || e.code == 8))
        {
          return 'q'; /* B or Back */
        }

      return e.code <= 127 ? (int)e.code : 0;
    }
#endif

#ifdef GENESIS_XBOX
  struct xbox_controller_buttonstate_s pad;
  ssize_t n = read(dev->fd, &pad, sizeof(pad));

  if (n < 0 && (errno == EAGAIN || errno == EINTR))
    {
      return 0;
    }

  if (n != sizeof(pad))
    {
      return -1;
    }

  unsigned held = 0;

  if (pad.b)
    {
      held |= 1;
    }

  if (pad.a)
    {
      held |= 2;
    }

  if (pad.start)
    {
      held |= 128;
    }

  if (pad.dpad_up || pad.stick_left_y < -8000)
    {
      held |= 4;
    }

  if (pad.dpad_down || pad.stick_left_y > 8000)
    {
      held |= 8;
    }

  if (pad.dpad_left || pad.stick_left_x < -8000)
    {
      held |= 16;
    }

  if (pad.dpad_right || pad.stick_left_x > 8000)
    {
      held |= 32;
    }

  if (pad.y)
    {
      held |= 64;
    }

  unsigned pressed = held & ~dev->held;

  dev->held = held;
  if (pressed & 64)
    {
      return 'r';
    }

  if (pressed & 1)
    {
      return 'q';
    }

  if (pressed & (2 | 128))
    {
      return '\n';
    }

  if (pressed & 4)
    {
      return 'w';
    }

  if (pressed & 8)
    {
      return 's';
    }

  if (pressed & 16)
    {
      return 'a';
    }

  if (pressed & 32)
    {
      return 'd';
    }
#else
  (void)dev;
#endif
  return 0;
}

#if defined(CONFIG_NXFONT_MONO5X8) && defined(CONFIG_FB_CMAP)
#define MENU_LCD

struct display
{
  struct fb_planeinfo_s plane;
  NXHANDLE font;
  int fd;
};

/**
 * @brief Check the physical L8 surface and install the four menu colors.
 */

static int
lcd_open(struct display *lcd)
{
  uint8_t red[] =
  {
    10, 238, 72, 143
  };

  uint8_t green[] =
  {
    23, 249, 224, 179
  };

  uint8_t blue[] =
  {
    42, 255, 202, 217
  };

  struct fb_cmap_s map =
  {
    .len = 4,
    .red = red,
    .green = green,
    .blue = blue
  };

  struct fb_videoinfo_s vi;
  struct fb_planeinfo_s *pi = &lcd->plane;
  int fd = open("/dev/fb0", O_RDWR);

  if (fd < 0)
    {
      return -1;
    }

  lcd->font = nxf_getfonthandle(FONTID_MONO5X8);
  if (!lcd->font || ioctl(fd, FBIOGET_VIDEOINFO, (unsigned long)&vi) < 0
      || ioctl(fd, FBIOGET_PLANEINFO, (unsigned long)pi) < 0
      || vi.xres != 1024
      || vi.yres != 600 || pi->bpp != 8 || !pi->fbmem || pi->stride < 1024
      || pi->fblen / pi->stride < 600
      || ioctl(fd, FBIOPUT_CMAP, (unsigned long)&map) < 0)
    {
      close(fd);
      return -1;
    }

  return fd;
}

/* MONO5X8 uses one MSB-first byte per row. All callers reserve 8*scale
 * scanlines. Clip long filenames before writing a partial character.
 */

static void
text(struct display *lcd, int y, const char *str, int scale, uint8_t ink)
{
  unsigned stride = lcd->plane.stride;
  uint8_t *line = (uint8_t *)lcd->plane.fbmem + y * stride;

  for (int x = 32; *str && x + 5 * scale <= 992; x += 5 * scale)
    {
      unsigned char c = *str++;

      if (c == ' ')
        {
          continue;
        }

      const struct nx_fontbitmap_s *g
          = nxf_getbitmap(lcd->font, c >= 33 && c <= 126 ? c : '?');
      if (!g)
        {
          continue;
        }

      for (int row = 0; row < 8; row++)
        {
          for (int col = 0; col < 5; col++)
            {
              if (g->bitmap[row] & (0x80 >> col))
                {
                  for (int dy = 0; dy < scale; dy++)
                    {
                      memset(line + (row * scale + dy) * stride + x
                             + col * scale, ink, scale);
                    }
                }
            }
        }
    }
}

/**
 * @brief Redraw the current page and highlight the selected cartridge.
 */

static void
draw(struct display *lcd, const char *const *names, size_t count, size_t pos,
     const char *number, const char *controls)
{
  char line[100];
  size_t first = pos / ROWS * ROWS;
  uint8_t *fb = lcd->plane.fbmem;
  unsigned stride = lcd->plane.stride;

  for (int y = 0; y < 600; y++)
    {
      memset(fb + y * stride, 0, 1024);
    }

  snprintf(line, sizeof(line), "SEGA GENESIS    Page %u/%u    Game %u/%u",
           (unsigned)(first / ROWS + 1), (unsigned)((count - 1) / ROWS + 1),
           (unsigned)pos + 1, (unsigned)count);
  text(lcd, 16, line, 3, 2);
  text(lcd, 50, controls, 2, 3);
  for (size_t i = first; i < first + ROWS && i < count; i++)
    {
      int y = 80 + (i - first) * 32;

      if (i == pos)
        {
          for (int j = 0; j < 30; j++)
            {
              memset(fb + (y + j) * stride + 16, 2, 992);
            }
        }

      snprintf(line, sizeof(line), "%4u  %s", (unsigned)i + 1, names[i]);
      text(lcd, y + 3, line, 3, i == pos ? 0 : 1);
    }

  text(lcd, 540, HELP, 2, 3);
  snprintf(line, sizeof(line), "Resolution: %ux%u      NSH number: %s_",
           genesis_resolution->w, genesis_resolution->h, number);
  text(lcd, 568, line, 2, 2);
#ifdef CONFIG_ARCH_DCACHE
  up_clean_dcache((uintptr_t)fb, (uintptr_t)fb + 600 * stride);
#endif
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: genesis_menu
 *
 * Description:
 *   Return the selected cartridge index or -1 on cancellation or error.
 ****************************************************************************/

int
genesis_menu(const char *const *names, size_t count, bool start_held)
{
  struct pollfd console =
  {
    .fd = STDIN_FILENO,
    .events = POLLIN
  };

  size_t pos = 0;
  size_t shown = SIZE_MAX;
  char number[11] = "";
  unsigned digits = 0;
  int result = -1;
  bool dirty = true;

  if (!names || !count || count > INT_MAX)
    {
      return -1;
    }

  /* Ignore the opening hold until release, for events and raw reports. */

  struct controller dev =
  {
    .suppress_start = start_held,
    .held = start_held ? 128u : 0u
  };

  const char *controls = connect_input(&dev);
#ifdef MENU_LCD
  struct display lcd =
  {
    0
  };

  lcd.fd = lcd_open(&lcd);
  if (lcd.fd < 0)
    {
      puts("Genesis: LCD unavailable");
    }

#endif
  puts(controls);
  puts(HELP);
  printf("Resolution: %ux%u\n", genesis_resolution->w,
         genesis_resolution->h);
  for (; ; )
    {
      size_t first = pos / ROWS * ROWS;
      int key = 0;

      if (dirty)
        {
#ifdef MENU_LCD
          if (lcd.fd >= 0)
            {
              draw(&lcd, names, count, pos, number, controls);
            }

#endif
          if (shown != first)
            {
              printf("\nGenesis   Page %u/%u\n",
                     (unsigned)(first / ROWS + 1),
                     (unsigned)((count - 1) / ROWS + 1));
              for (size_t i = first; i < first + ROWS && i < count; i++)
                {
                  printf("%4u  %s\n", (unsigned)i + 1, names[i]);
                }

              shown = first;
            }

          printf("\rSelected %u/%u   Number: %-10s", (unsigned)pos + 1,
                 (unsigned)count, number);
          fflush(stdout);
          dirty = false;
        }

      if (dev.fd >= 0)
        {
          key = controller_key(&dev);
          if (key < 0)
            {
              close(dev.fd);
              dev.fd = -1;
              controls = "NSH console";
              puts("\nController disconnected; using NSH");
              dirty = true;
              continue;
            }
        }

      if (!key && dev.fd >= 0)
        {
          /* Do not mix serial commands into the selected USB stream. */

          usleep(16000);
          continue;
        }

      if (!key)
        {
          if (console.fd < 0)
            {
              result = -EIO;
              break;
            }

          int rc = poll(&console, 1, -1);

          if (!rc || (rc < 0 && errno == EINTR))
            {
              continue;
            }

          if (rc < 0 || !(console.revents & POLLIN))
            {
              console.fd = -1;
              continue;
            }

          unsigned char ch;
          ssize_t n = read(STDIN_FILENO, &ch, 1);

          if (n < 0 && (errno == EAGAIN || errno == EINTR))
            {
              continue;
            }

          if (n != 1)
            {
              console.fd = -1;
              continue;
            }

          key = ch;
        }

      dirty = true;
      if (key == 'r' || key == 'R')
        {
          genesis_cycle_resolution();
          continue;
        }

      if (key >= '0' && key <= '9')
        {
          if (digits < sizeof(number) - 1)
            {
              number[digits++] = key;
            }

          number[digits] = '\0';
          continue;
        }

      if (key == 8 || key == 127)
        {
          if (digits)
            {
              number[--digits] = '\0';
            }

          continue;
        }

      if (key == 'q' || key == 'Q' || key == 27 || key == 3)
        {
          break;
        }

      if (key == '\r' || key == '\n' || key == 'z' || key == 'Z')
        {
          if (!digits)
            {
              result = pos;
              break;
            }

          uint64_t value = 0;

          for (unsigned i = 0; i < digits; i++)
            {
              value = value * 10 + (number[i] - '0');
            }

          if (value && value <= count)
            {
              result = value - 1;
              break;
            }

          puts("\nInvalid number");
        }
      else if (key == 'w' || key == 'W')
        {
          pos = pos ? pos - 1 : count - 1;
        }
      else if (key == 's' || key == 'S')
        {
          pos = pos + 1 < count ? pos + 1 : 0;
        }
      else if (key == 'a' || key == 'A')
        {
          pos = first ? first - ROWS : (count - 1) / ROWS * ROWS;
        }
      else if (key == 'd' || key == 'D')
        {
          pos = first + ROWS < count ? first + ROWS : 0;
        }
      else
        {
          continue;
        }

      digits = 0;
      number[0] = '\0';
    }

  putchar('\n');
#ifdef MENU_LCD
  if (lcd.fd >= 0)
    {
      close(lcd.fd);
    }

#endif
  if (dev.fd >= 0)
    {
      close(dev.fd);
    }

  return result;
}
