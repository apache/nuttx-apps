/****************************************************************************
 * apps/games/sega_genesis/src/genesis_input.h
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
 * @file genesis_input.h
 * @brief Select one input device for the browser or a cartridge.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_INPUT_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_INPUT_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <fcntl.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifdef CONFIG_USBHOST_XBOXCONTROLLER
#  define GENESIS_XBOX
#  if defined(CONFIG_INPUT_KEYBOARD) && !defined(CONFIG_INPUT_KEYBOARD_BYTESTREAM)
#    define GENESIS_XBOX_EVENTS
#  endif
#endif

#if defined(CONFIG_USBHOST_HIDKBD) && !defined(CONFIG_HIDKBD_RAWSCANCODES) && \
    !defined(CONFIG_INPUT_KEYBOARD_BYTESTREAM)
#  define GENESIS_USB_KEYBOARD
#endif

/****************************************************************************
 * Public Types
 ****************************************************************************/

enum genesis_input_e
{
  GENESIS_CONSOLE,
  GENESIS_HID,
  GENESIS_PAD_EVENTS,
  GENESIS_PAD_RAW
};

/****************************************************************************
 * Inline Functions
 ****************************************************************************/

/**
 * @brief Open the highest priority available input without waiting for USB.
 * @param[out] fd Owned descriptor to close on exit, or -1 for NSH.
 * @return The report format to use for this descriptor.
 */

static inline enum genesis_input_e genesis_input_open(int *fd)
{
#ifdef GENESIS_XBOX_EVENTS
  *fd = open("/dev/xboxkbda", O_RDONLY | O_NONBLOCK);
  if (*fd >= 0)
    {
      return GENESIS_PAD_EVENTS;
    }

#endif
#ifdef GENESIS_XBOX
  *fd = open("/dev/xboxa", O_RDONLY | O_NONBLOCK);
  if (*fd >= 0)
    {
      return GENESIS_PAD_RAW;
    }

#endif
#ifdef GENESIS_USB_KEYBOARD
  *fd = open("/dev/kbda", O_RDONLY | O_NONBLOCK);
  if (*fd >= 0)
    {
      return GENESIS_HID;
    }

#endif
  *fd = -1;
  return GENESIS_CONSOLE;
}

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_INPUT_H */
