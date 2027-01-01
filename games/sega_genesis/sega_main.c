/****************************************************************************
 * apps/games/sega_genesis/sega_main.c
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
 * @file sega_main.c
 * @brief NSH entry point, microSD discovery and game selection loop.
 *
 * The launcher owns the emulator and display until the browser exits. Each
 * cartridge session releases its ROM and restores scanout before control
 * returns to the browser. A direct path bypasses directory scanning.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/statfs.h>
#ifdef __linux__
#include <linux/magic.h>
#endif
#include "genesis_launch.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define LIBRARY "/mnt/sega"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/**
 * @brief Reuse an existing FAT mount before opening the microSD partition.
 */

static int
mount_card(void)
{
  struct statfs fs;

  if (statfs("/mnt", &fs) == 0 && fs.f_type == MSDOS_SUPER_MAGIC)
    {
      return 0;
    }

  if (mkdir("/mnt", 0755) < 0 && errno != EEXIST)
    {
      return -1;
    }

  if (mount("/dev/mmcsd0p0", "/mnt", "vfat", 0, NULL) < 0 && errno != EBUSY)
    {
      return -1;
    }

  return 0;
}

/****************************************************************************
 * Name: by_name
 *
 * Description:
 *   Compare cartridge names for the browser list.
 ****************************************************************************/

static int
by_name(const void *a, const void *b)
{
  return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

/**
 * @brief Build a sorted list and keep it alive across sequential game
 *     sessions.
 * @param start_held Ignore the Start press that returned from a game.
 * @return Zero on cancellation, one on scan or input failure.
 */

static int
browse(bool start_held)
{
  int result = 1;
  const char *folder = LIBRARY;
  DIR *dir = opendir(folder);

  if (!dir && errno == ENOENT)
    {
      /* Existing cards have cartridges in the root. */

      folder = "/mnt";
      dir = opendir(folder);
    }

  if (!dir)
    {
      printf("Genesis: cannot open %s (errno=%d)\n", folder, errno);
      return 1;
    }

  const char **names = NULL;
  size_t count = 0;
  size_t capacity = 0;
  char path[PATH_MAX];

  for (; ; )
    {
      errno = 0;
      struct dirent *entry = readdir(dir);

      if (!entry)
        {
          if (errno && errno != ENOENT)
            {
              printf("Genesis: directory read failed (%d)\n", errno);
              goto done;
            }
          break;
        }

      const char *name = entry->d_name;
      const char *ext = strrchr(name, '.');

      if (*name == '.' || !ext
          || (strcasecmp(ext, ".gen") && strcasecmp(ext, ".md")
              && strcasecmp(ext, ".bin")))
        {
          continue;
        }

      if (strpbrk(name, "\r\n\033/"))
        {
          continue;
        }

      int n = snprintf(path, sizeof path, "%s/%s", folder, name);

      if (n < 0 || (size_t)n >= sizeof path || !genesis_candidate(path))
        {
          continue;
        }

      if (count == capacity)
        {
          if (capacity > INT_MAX / (2 * sizeof *names))
            {
              goto no_memory;
            }

          capacity = capacity ? capacity * 2 : 16;
          const char **more = realloc(names, capacity * sizeof *names);

          if (!more)
            {
              goto no_memory;
            }

          names = more;
        }

      names[count] = strdup(name);
      if (!names[count])
        {
          goto no_memory;
        }

      count++;
    }

  closedir(dir);
  dir = NULL;
  if (!count)
    {
      puts("Genesis: put raw .gen, .md or .bin games in " LIBRARY);
      goto done;
    }

  qsort(names, count, sizeof *names, by_name);
  for (; ; )
    {
      int pick = genesis_menu(names, count, start_held);

      if (pick < -1)
        {
          puts("Genesis: menu input lost");
          goto done;
        }

      if (pick < 0 || (size_t)pick >= count)
        {
          break;
        }

      snprintf(path, sizeof path, "%s/%s", folder, names[pick]);
      int rc = genesis_launch(path);

      start_held = rc == GENESIS_RETURN_MENU;
      if (rc && !start_held)
        {
          puts("Genesis: game failed; returning to menu");
        }
    }

  result = 0;
  goto done;
no_memory:
  puts("Genesis: not enough memory for game list");
done:
  if (dir)
    {
      closedir(dir);
    }

  while (count)
    {
      free((void *)names[--count]);
    }

  free(names);
  return result;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/**
 * @brief Run the cartridge browser or open a single ROM.
 * @param argc Argument count including the command name.
 * @param argv Command name and optional absolute ROM path.
 * @return Zero on normal exit, -EBUSY if running, or nonzero on failure.
 */

int
sega_main(int argc, char **argv)
{
  static bool running;
  int result = 1;

  if (__atomic_test_and_set(&running, __ATOMIC_ACQUIRE))
    {
      return -EBUSY;
    }

  if (argc != 1 && (argc != 2 || argv[1][0] != '/'))
    {
      puts("Usage: sega [absolute-ROM-path]");
    }
  else if ((argc == 1 || !strncmp(argv[1], "/mnt/", 5)) && mount_card() < 0)
    {
      printf("Genesis: SD mount failed (errno=%d)\n", errno);
    }
  else
    {
      result = argc == 1 ? browse(false) : genesis_launch(argv[1]);
      if (result == GENESIS_RETURN_MENU)
        {
          if (mount_card() < 0)
            {
              printf("Genesis: SD mount failed (errno=%d)\n", errno);
              result = 1;
            }
          else
            {
              result = browse(true);
            }
        }
    }

  __atomic_clear(&running, __ATOMIC_RELEASE);
  return result;
}
