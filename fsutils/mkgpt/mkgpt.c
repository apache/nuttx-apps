/****************************************************************************
 * apps/fsutils/mkgpt/mkgpt.c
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

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <string.h>
#include <nuttx/debug.h>

#include <sys/stat.h>
#include <sys/ioctl.h>

#include <nuttx/crc32.h>

#include "mkgpt.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int usage(void)
{
  fprintf(stderr,
    "usage: mkgpt write <disk> [ <partition> ]*\n"
    "       mkgpt read <disk>\n"
    "\n"
    "partition:  [<name>]:<size>[kmg][=linux|=swap|=efi]\n"
    "       or:  @<file-of-partitions>\n"
    );
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char **argv)
{
  struct mkgpt_s ctx;
  FAR const char *device;
  int ret;
  bool verify = false;

  if (argc < 2)
    {
      return usage();
    }

  device = argv[2];
  if (!strcmp(argv[1], "write") && argc >= 3)
    {
      argc -= 2;
      argv += 2;
    }
  else if (!strcmp(argv[1], "read"))
    {
      verify = true;
    }
  else
    {
      return usage();
    }

  if (verify)
    {
      return mkgpt_verify(device);
    }

  ret = mkgpt_init(&ctx, device);
  if (ret < 0)
    {
      return ret;
    }

  while (argc > 1)
    {
      if (argv[1][0] == '@')
        {
          FAR FILE *f;
          char line[256];

          f = fopen(argv[1] + 1, "r");
          if (!f)
            {
              ret = -errno;
              fprintf(stderr, "cannot read partitions from '%s\n", argv[1]);
              mkgpt_abort(&ctx);
              return ret;
            }

          while (fgets(line, sizeof(line), f))
            {
              ret = mkgpt_parse(&ctx, line, strlen(line));
              if (ret < 0)
                {
                  fclose(f);
                  mkgpt_abort(&ctx);
                  return ret;
                }
            }

          fclose(f);
        }
      else
        {
          ret = mkgpt_parse(&ctx, argv[1], strlen(argv[1]));
          if (ret < 0)
            {
              mkgpt_abort(&ctx);
              return ret;
            }
        }

      argc--;
      argv++;
    }

  return mkgpt_finish(&ctx);
}
