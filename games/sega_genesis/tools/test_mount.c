/****************************************************************************
 * apps/games/sega_genesis/tools/test_mount.c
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
 * @file test_mount.c
 * @brief Exercise cartridge discovery, launch locking and mount recovery.
 */

/* Real directory scan and loader; substitute the mount, menu and CPU. */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdio.h>
#include <dirent.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/statfs.h>
#include <linux/magic.h>
#include "genesis_launch.h"
#include "genesis_render.h"
#include "genesis_musashi.h"
#include "genesis_vdp.h"

int sega_main(int, char **);

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int mounted;
static int attempts;
static int probes;
static int blocked;
static int picks;
static const char *folder;
DIR *__real_opendir(const char *);

/****************************************************************************
 * Public Functions
 ****************************************************************************/

DIR *__wrap_opendir(const char *path)
{
  assert(mounted && !strcmp(path, "/mnt/sega"));
  return __real_opendir(folder);
}

int genesis_menu(const char *const *names, size_t count, bool start_held)
{
  static const char *expected[] =
  {
    "a Test.MD", "B.gen", "c.BIN", "demo.gen"
  };

  if (probes == 5)
    {
      assert(start_held);
      return -1;
    }

  assert(count == 4);
  for (int i = 0; i < 4; i++)
    {
      assert(!strcmp(names[i], expected[i]));
    }

  return picks < 4 ? picks++ : -1;
}

int __wrap_statfs(const char *path, struct statfs *st)
{
  assert(!strcmp(path, "/mnt"));
  st->f_type = mounted ? MSDOS_SUPER_MAGIC : PROC_SUPER_MAGIC;
  return 0;
}

int __wrap_mkdir(const char *path, mode_t mode)
{
  assert(!strcmp(path, "/mnt"));
  errno = EEXIST;
  return -1;
}

int __wrap_mount(const char *dev, const char *path, const char *type,
                 unsigned long flags, const void *data)
{
  attempts++;
  if (mounted || blocked)
    {
      errno = ENOTDIR;
      return -1;
    }

  mounted = 1;
  return 0;
}

int __real_open(const char *, int, ...);

int __wrap_open(const char *p, int flags, ...)
{
  char file[512];

  assert(!strncmp(p, "/mnt/sega/", 10));
  snprintf(file, sizeof file, "%s/%s", folder, p + 10);
  return __real_open(file, flags);
}

int genesis_run(const uint8_t *rom, size_t len, const char *fb)
{
  if (probes == 4)
    {
      probes++;
      return GENESIS_RETURN_MENU;
    }

  assert(genesis_active->pal == (probes == 0));
  assert(sega_main(1, NULL) == -EBUSY);
  probes++;
  return 0;
}

void genesis_render_close(void)
{
}

int main(int argc, char **argv)
{
  folder = argv[1];
  assert(sega_main(1, argv) == 0 && probes == 4 && attempts == 1);
  char *missing[] =
  {
    "sega", "/mnt/sega/missing.gen"
  };

  assert(sega_main(2, missing) != 0 && attempts == 1);
  assert(sega_main(1, argv) == 0 && probes == 4 && attempts == 1);
  char *direct[] =
  {
    "sega", "/mnt/sega/B.gen"
  };

  assert(sega_main(2, direct) == 0 && probes == 5);
  mounted = 0;
  blocked = 1;
  assert(sega_main(1, argv) != 0 && attempts == 2);
  return 0;
}
