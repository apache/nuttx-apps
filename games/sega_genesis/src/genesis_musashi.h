/****************************************************************************
 * apps/games/sega_genesis/src/genesis_musashi.h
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
 * @file genesis_musashi.h
 * @brief Start a 68000 session using a caller-owned cartridge image.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_MUSASHI_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_MUSASHI_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stddef.h>
#include <stdint.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

#ifdef GENESIS_FAST_DISPATCH
/**
 * @brief Invalidate instruction slots on cartridge load or removal.
 * @param[in] size Mapped ROM length in bytes, or zero on removal.
 */

void genesis_dispatch_reset(size_t size);
#endif

/**
 * @brief Run the emulated 68000 with the current cartridge profile.
 * @param rom Borrowed big-endian image, valid until the call returns.
 * @param len Image size in bytes.
 * @param fbdev Framebuffer path for interactive playback.
 * @return Zero on success, GENESIS_RETURN_MENU for a long Start press, or an
 *     error.
 */

int genesis_run(const uint8_t *rom, size_t len, const char *fbdev);

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_MUSASHI_H */
