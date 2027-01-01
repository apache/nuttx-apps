/****************************************************************************
 * apps/games/sega_genesis/tools/fb_host.h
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
 * @file fb_host.h
 * @brief Minimal NuttX framebuffer definitions for Linux host tests.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_TOOLS_FB_HOST_H
#define __APPS_GAMES_SEGA_GENESIS_TOOLS_FB_HOST_H

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FBIOGET_VIDEOINFO 1
#define FBIOGET_PLANEINFO 2
#define FBIOPUT_CMAP 3

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct fb_videoinfo_s
{
  unsigned xres;
  unsigned yres;
};

struct fb_planeinfo_s
{
  unsigned stride;
  unsigned bpp;
  unsigned fblen;
  void *fbmem;
};

struct fb_cmap_s
{
  unsigned first;
  unsigned len;
  unsigned char *red;
  unsigned char *green;
  unsigned char *blue;
};

#endif /* __APPS_GAMES_SEGA_GENESIS_TOOLS_FB_HOST_H */
