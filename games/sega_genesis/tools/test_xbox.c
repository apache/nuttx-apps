/****************************************************************************
 * apps/games/sega_genesis/tools/test_xbox.c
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
 * @file test_xbox.c
 * @brief Verify Xbox event and raw-report mappings and device fallback.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <sys/types.h>
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <nuttx/input/keyboard.h>
#include "genesis_musashi.c"
#include "genesis_menu.c"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static unsigned cycles;

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void genesis_cycle_resolution(void)
{
  cycles++;
}

const struct genesis_profile *genesis_active;
static int source = 1;
static bool keyboard;
static int drop;
static int calls;
static struct keyboard_event_s q[16];
static unsigned count;
static unsigned pos;

int __wrap_open(const char *p, int flags, ...)
{
  calls++;
  assert(flags & O_NONBLOCK);
  if (source == 1 && !strcmp(p, "/dev/xboxkbda"))
    {
      return 42;
    }

  if (source == 2 && !strcmp(p, "/dev/xboxa"))
    {
      return 43;
    }

  if (keyboard && !strcmp(p, "/dev/kbda"))
    {
      return 44;
    }

  errno = ENOENT;
  return -1;
}

int __wrap_close(int fd)
{
  assert(fd == 42 || fd == 43 || fd == 44);
  return 0;
}

ssize_t __wrap_read(int fd, void *buf, size_t len)
{
  if (drop)
    {
      errno = ENODEV;
      return -1;
    }

  if (fd == 43)
    {
      struct xbox_controller_buttonstate_s r =
      {
        .a = true, .dpad_up = true
      };

      memcpy(buf, &r, sizeof r);
      return sizeof r;
    }

  assert((fd == 42 || fd == 44) && len >= sizeof(q[0]));
  if (pos == count)
    {
      errno = EAGAIN;
      return -1;
    }

  memcpy(buf, &q[pos++], sizeof q[0]);
  return sizeof q[0];
}

int main(void)
{
  struct controller dev =
  {
    0
  };

  keyboard = true;
  connect_input(&dev);
  assert(dev.fd == 42);
  q[0].type = KEYBOARD_PRESS;
  q[0].code = 27;
  count = 1;
  assert(controller_key(&dev) == '\n');
  close(dev.fd);
  pos = 0;
  count = 0;
  source = 2;
  connect_input(&dev);
  assert(dev.fd == 43);
  close(dev.fd);
  source = 0;
  connect_input(&dev);
  assert(dev.fd == 44);
  q[0].type = KEYBOARD_PRESS;
  q[0].code = 27;
  count = 1;
  assert(controller_key(&dev) == 27);
  pos = 0;
  count = 0;
  close(dev.fd);
  keyboard = false;
  connect_input(&dev);
  assert(dev.fd < 0);
  source = 1;
  keyboard = true;
  calls = 0;
  assert(play_input_open() < 0 && calls == 1);
  assert(g_xbox_fd == 42);
  struct keyboard_event_s y =
  {
    .type = KEYBOARD_SPECPRESS, .code = KEYCODE_LSHIFT
  };

  xbox_event(&y);
  xbox_event(&y);
  y.type = KEYBOARD_SPECREL;
  xbox_event(&y);
  assert(cycles == 1 && !g_buttons);
  struct start_hold hold =
  {
    0
  };

  struct keyboard_event_s start =
  {
    .type = KEYBOARD_PRESS, .code = 27
  };

  xbox_event(&start);
  assert(!start_menu(&hold, g_buttons, 500));
  assert(!start_menu(&hold, g_buttons, 3000499));
  assert(start_menu(&hold, g_buttons, 3000500));
  start.type = KEYBOARD_RELEASE;
  xbox_event(&start);
  assert(!start_menu(&hold, g_buttons, 4000000));
  unsigned code[] =
  {
    KEYCODE_UP, KEYCODE_DOWN, KEYCODE_LEFT,  KEYCODE_RIGHT,
    '\n',       ' ',          KEYCODE_LCTRL, 27
  };

  for (int i = 0; i < 8; i++)
    {
      int type = i < 4 || i == 6 ? KEYBOARD_SPECPRESS : KEYBOARD_PRESS;

      q[count++] = (struct keyboard_event_s)
      {
        .type = type, .code = code[i]
      };

      xbox_poll();
      xbox_poll();
      assert(g_buttons == (1 << i));
      q[count++] = (struct keyboard_event_s)
      {
        .type = type + 1, .code = code[i]
      };

      xbox_poll();
      assert(!g_buttons);
    }

  pos = count = 0;
  for (int i = 4; i < 8; i++)
    {
      q[count++] = (struct keyboard_event_s)
      {
        .type = i == 6 ? KEYBOARD_SPECPRESS
        : KEYBOARD_PRESS,
        .code = code[i]
      };
    }

  xbox_poll();
  assert(g_buttons == 240);
  g_pad_data = 0x40;
  assert((pad_read() & 0x30) == 0);
  g_pad_data = 0;
  assert((pad_read() & 0x30) == 0);
  drop = 1;
  xbox_poll();
  assert(g_xbox_fd < 0 && !g_buttons);
  drop = 0;
  source = 2;
  keyboard = false;
  calls = 0;
  assert(play_input_open() < 0 && calls == 2);
  xbox_poll();
  assert(g_buttons == (PAD_UP | PAD_A));
  drop = 1;
  xbox_poll();
  assert(g_xbox_fd < 0 && !g_buttons);
  source = 0;
  keyboard = true;
  calls = 0;
  struct usb_pad usb =
  {
    .fd = play_input_open()
  };

  assert(calls == 3 && usb.fd == 44 && g_xbox_fd < 0);
  drop = 0;
  pos = 0;
  count = 1;
  q[0].type = KEYBOARD_PRESS;
  q[0].code = 'z';
  assert(!usb_poll(&usb) && g_buttons == PAD_A);
  close(usb.fd);
  keyboard = false;
  calls = 0;
  assert(play_input_open() < 0 && g_xbox_fd < 0 && calls == 3);
  puts("PASS menu and gameplay: Xbox before HID before NSH");
  puts(
      "PASS: directions, A/B/X, Start, hold, release, "
      "quit chord, unplug, raw and NSH fallback");
}
