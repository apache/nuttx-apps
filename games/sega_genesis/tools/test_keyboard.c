/****************************************************************************
 * apps/games/sega_genesis/tools/test_keyboard.c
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
 * @file test_keyboard.c
 * @brief Check USB key transitions, aliases, long presses and disconnects.
 */

/* Host checks for USB keyboard events, using the target event definitions. */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <sys/types.h>
#include <stdint.h>
#include <assert.h>
#include <nuttx/input/keyboard.h>
#include "genesis_musashi.c"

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

static struct keyboard_event_s queue[32];
static unsigned count;
static unsigned pos;
static int failure;

ssize_t __wrap_read(int fd, void *buf, size_t len)
{
  assert(fd == 42 && len == sizeof(queue[0]));
  if (pos == count)
    {
      errno = failure ? ENODEV : EAGAIN;
      return -1;
    }

  memcpy(buf, &queue[pos++], len);
  return len;
}

int __wrap_close(int fd)
{
  assert(fd == 42);
  return 0;
}

static void send_key(unsigned type, unsigned code)
{
  queue[count++] = (struct keyboard_event_s)
  {
    .type = type, .code = code
  };
}

int main(void)
{
  struct usb_pad pad =
  {
    .fd = 42
  };

  send_key(KEYBOARD_PRESS, 'r');
  send_key(KEYBOARD_PRESS, 'r');
  send_key(KEYBOARD_RELEASE, 'r');
  assert(!usb_poll(&pad) && cycles == 1 && !g_buttons);
  struct start_hold hold =
  {
    0
  };

  send_key(KEYBOARD_PRESS, '\n');
  assert(!usb_poll(&pad) && g_buttons == PAD_START);
  assert(!start_menu(&hold, g_buttons, 0));
  assert(!start_menu(&hold, g_buttons, 2999999));
  send_key(KEYBOARD_RELEASE, '\n');
  assert(!usb_poll(&pad) && !start_menu(&hold, g_buttons, 3000000));
  assert(!start_menu(&hold, PAD_START, 5000000000ull));
  assert(!start_menu(&hold, PAD_START, 5002999999ull));
  assert(start_menu(&hold, PAD_START, 5003000000ull));
  unsigned keys[] =
  {
    'w', 'S', 'a', 'd', 'Z', 'x', 'C', '\n'
  };

  for (unsigned i = 0; i < 8; i++)
    {
      send_key(KEYBOARD_PRESS, keys[i]);
      assert(!usb_poll(&pad) && g_buttons == (1u << i));
      assert(!usb_poll(&pad) && g_buttons == (1u << i));
      send_key(KEYBOARD_RELEASE, keys[i]);
      assert(!usb_poll(&pad) && !g_buttons);
    }

  send_key(KEYBOARD_SPECPRESS, KEYCODE_LEFT);
  send_key(KEYBOARD_PRESS, 'a');
  send_key(KEYBOARD_PRESS, 'x');
  send_key(KEYBOARD_RELEASE, 'a');
  assert(!usb_poll(&pad) && g_buttons == (PAD_LEFT | PAD_B));
  send_key(KEYBOARD_SPECREL, KEYCODE_LEFT);
  assert(!usb_poll(&pad) && g_buttons == PAD_B);
  send_key(KEYBOARD_RELEASE, 'q');
  assert(!usb_poll(&pad));
  send_key(KEYBOARD_PRESS, 27);
  assert(usb_poll(&pad));
  send_key(KEYBOARD_PRESS, 'Q');
  assert(usb_poll(&pad));
  failure = 1;
  assert(!usb_poll(&pad) && pad.fd < 0 && !g_buttons);
  puts(
      "PASS USB keyboard: hold, release, simultaneous "
      "keys, aliases, exit and input loss");
}
