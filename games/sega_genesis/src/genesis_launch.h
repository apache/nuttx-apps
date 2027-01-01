/****************************************************************************
 * apps/games/sega_genesis/src/genesis_launch.h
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
 * @file genesis_launch.h
 * @brief Contracts between the game browser, cartridge loader and CPU.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_LAUNCH_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_LAUNCH_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdbool.h>
#include <stddef.h>

/****************************************************************************
 * Public Types
 ****************************************************************************/

/**
 * @brief Settings for one cartridge, valid through framebuffer cleanup.
 */

struct genesis_profile
{
  bool pal;     /**< Use 313 scanlines per guest frame instead of 262. */
};

/**
 * @brief Requested viewport in pixels, before fitting it to the panel.
 */

struct genesis_resolution
{
  unsigned w;
  unsigned h;
};

enum
{
  GENESIS_RETURN_MENU = 2
};

/****************************************************************************
 * Public Data
 ****************************************************************************/

/** @brief Selected viewport, retained when switching cartridges. */

extern const struct genesis_resolution *genesis_resolution;

/** @brief Borrowed session profile, or NULL between launches. */

extern const struct genesis_profile *genesis_active;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/**
 * @brief Cycle the viewport without changing panel timing.
 */

void genesis_cycle_resolution(void);

/**
 * @brief Load and run one cartridge, then close video before releasing its
 *     bytes.
 * @param path Path to a raw, big-endian Genesis ROM.
 * @retval 0 Normal exit.
 * @retval GENESIS_RETURN_MENU Start was held for three seconds.
 * @return Other nonzero values indicate failure.
 * @pre The caller owns the exclusive launcher lock.
 */

int genesis_launch(const char *path);

/**
 * @brief Check a cartridge header without allocating the full ROM.
 * @param path Candidate file in the game directory.
 * @return True for a readable image with a plausible reset vector.
 */

bool genesis_candidate(const char *path);

/**
 * @brief Wait for a game selection on the LCD or console.
 * @param names Borrowed array of sorted filenames.
 * @param count Number of entries in names.
 * @param start_held Ignore the opening Start press until release.
 * @return Zero-based selection, -1 to cancel, or -EIO if all inputs fail.
 */

int genesis_menu(const char *const *names, size_t count, bool start_held);

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_LAUNCH_H */
