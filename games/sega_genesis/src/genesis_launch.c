/****************************************************************************
 * apps/games/sega_genesis/src/genesis_launch.c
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
 * @file genesis_launch.c
 * @brief Validate cartridges, select timing profiles and own the ROM buffer.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "genesis_launch.h"
#include "genesis_vdp.h"
#include "genesis_musashi.h"
#include "genesis_render.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if defined(CONFIG_GAMES_SEGA_GENESIS_DISPLAY_320X240)
#define INITIAL_MODE 0
#elif defined(CONFIG_GAMES_SEGA_GENESIS_DISPLAY_640X480)
#define INITIAL_MODE 1
#elif defined(CONFIG_GAMES_SEGA_GENESIS_DISPLAY_800X640)
#define INITIAL_MODE 2
#elif defined(CONFIG_GAMES_SEGA_GENESIS_DISPLAY_1024X768)
#define INITIAL_MODE 3
#else
#define INITIAL_MODE 4
#endif

#define ROM_MAX (8u * 1024u * 1024u)

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Same launcher task owns the menu, input polling and frame presentation. */

static const struct genesis_resolution modes[] =
{
  {
    320, 240
  },
  {
    640, 480
  },
  {
    800, 640
  },
  {
    1024, 768
  },
  {
    1024, 600
  }
};

/****************************************************************************
 * Public Data
 ****************************************************************************/

const struct genesis_profile *genesis_active;
const struct genesis_resolution *genesis_resolution = &modes[INITIAL_MODE];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: be32
 *
 * Description:
 *   Decode a big-endian long word from the cartridge header.
 ****************************************************************************/

static uint32_t
be32(const uint8_t *p)
{
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8)
         | p[3];
}

/**
 * @brief Choose PAL for Europe-only cartridges using the region field.
 *
 * Older headers use letters and newer ones use a hexadecimal mask.
 * Prefer NTSC for mixed regions or an unspecified territory.
 */

static bool
region_pal(const uint8_t *region)
{
  unsigned mask = 0;

  if (!memcmp(region, "EUR", 3))
    {
      return true;
    }

  for (unsigned i = 0; i < 16; ++i)
    {
      unsigned c = region[i];

      if (c == 'U' || c == 'J')
        {
          return false;
        }

      if (c == 'E')
        {
          mask |= 8;
        }
      else if (c >= '0' && c <= '9')
        {
          mask |= c - '0';
        }
      else if (c >= 'A' && c <= 'F')
        {
          mask |= c - 'A' + 10;
        }
    }

  return (mask & 8u) && !(mask & 5u);
}

/**
 * @brief Check the console signature and alignment of the reset program
 *     counter.
 */

static bool
valid_header(const uint8_t *p, size_t len)
{
  uint32_t pc = be32(p + 4);

  return !memcmp(p + 0x100, "SEGA", 4) && !(pc & 1u) && pc < len;
}

/**
 * @brief Read exactly the requested bytes, retrying interrupted reads.
 */

static bool
read_all(int fd, uint8_t *p, size_t left)
{
  while (left)
    {
      ssize_t n = read(fd, p, left);

      if (n < 0 && errno == EINTR)
        {
          continue;
        }

      if (n <= 0)
        {
          return false;
        }

      p += n;
      left -= n;
    }

  return true;
}

/**
 * @brief Open a regular file and reject sizes outside the cartridge address
 *     range.
 * @param path Cartridge filename.
 * @param[out] len File size in bytes on success.
 * @return A descriptor owned by the caller, or -1 on failure.
 */

static int
open_rom(const char *path, size_t *len)
{
  struct stat st;
  int fd = open(path, O_RDONLY);

  if (fd < 0)
    {
      return -1;
    }

  if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 512
      || (uint64_t)st.st_size > ROM_MAX || (st.st_size & 1))
    {
      close(fd);
      return -1;
    }

  *len = st.st_size;
  return fd;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: genesis_cycle_resolution
 *
 * Description:
 *   Advance to the next viewport and wrap at the end of the list.
 ****************************************************************************/

void
genesis_cycle_resolution(void)
{
  size_t next = (size_t)(genesis_resolution - modes) + 1;

  genesis_resolution = &modes[next % (sizeof modes / sizeof modes[0])];
  printf("\nGenesis resolution: %ux%u\n", genesis_resolution->w,
         genesis_resolution->h);
}

/****************************************************************************
 * Name: genesis_candidate
 *
 * Description:
 *   Check a candidate header without loading the complete cartridge.
 ****************************************************************************/

bool
genesis_candidate(const char *path)
{
  uint8_t header[512];
  size_t len;
  int fd = open_rom(path, &len);

  if (fd < 0)
    {
      return false;
    }

  bool ok = read_all(fd, header, sizeof header) && valid_header(header, len);

  close(fd);
  return ok;
}

/****************************************************************************
 * Name: genesis_launch
 *
 * Description:
 *   Keep the ROM and timing profile valid until emulation ends.
 ****************************************************************************/

int
genesis_launch(const char *path)
{
  struct genesis_profile game =
  {
    0
  };

  size_t len;
  int fd = open_rom(path, &len);

  if (fd < 0)
    {
      puts("Genesis: cannot open ROM or invalid file size");
      return 1;
    }

  uint8_t *rom = malloc(len);
  bool ok = rom && read_all(fd, rom, len) && valid_header(rom, len);

  close(fd);
  if (!ok)
    {
      puts(rom ? "Genesis: read error or invalid cartridge header"
               : "Genesis: insufficient memory for cartridge");
      free(rom);
      return 1;
    }

  game.pal = region_pal(rom + 0x1f0);
  printf("Genesis: %s, %lu bytes\n", game.pal ? "PAL" : "NTSC",
         (unsigned long)len);
  genesis_active = &game;
  int rc = genesis_run(rom, len, "/dev/fb0");

  genesis_render_close();
  genesis_active = NULL;
  free(rom);
  return rc;
}
