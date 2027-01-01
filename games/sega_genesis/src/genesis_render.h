/****************************************************************************
 * apps/games/sega_genesis/src/genesis_render.h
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
 * @file genesis_render.h
 * @brief Framebuffer lifetime, frame presentation and profiling interfaces.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_RENDER_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_RENDER_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/**
 * @brief Print scanout synchronization counters when enabled.
 */

void genesis_scan_report(void);

/**
 * @brief Restore the original scanout page and release display resources.
 * @note A pending LTDC reload can defer freeing the spare page.
 */

void genesis_render_close(void);

/**
 * @brief Select a diagnostic layer view, falling back to the composite view.
 */

void genesis_render_set_view(unsigned view);

/**
 * @brief Compose one frame and present it at the requested deadline.
 * @param device NuttX framebuffer device path.
 * @param ready Optional pacing callback used by interactive playback.
 * @param arg Opaque context passed to the callback.
 * @return Zero on success or a negative value on display failure.
 */

int genesis_render_paced(const char *device, void (*ready)(void *),
                         void *arg);

/**
 * @brief Render the current VDP state without a pacing callback.
 */

int genesis_render_snapshot(const char *device);

/**
 * @brief Print accumulated rendering costs by stage.
 * Includes DMA2D transfer costs.
 */

void genesis_render_print_perf(void);

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_RENDER_H */
