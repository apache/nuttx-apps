/****************************************************************************
 * apps/examples/psdump/psdump_main.c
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

#include <nuttx/config.h>

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PSDUMP_DEFAULT_INTERVAL  5

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: psdump_usage
 ****************************************************************************/

static void psdump_usage(FAR const char *progname)
{
  printf("Usage: %s [-i <interval_sec>]\n"
         "  -i : ps dump interval in seconds (default %d)\n"
         "Dumps the task list periodically until interrupted (Ctrl-C).\n",
         progname, PSDUMP_DEFAULT_INTERVAL);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int interval = PSDUMP_DEFAULT_INTERVAL;
  int opt;

  while ((opt = getopt(argc, argv, "i:h")) != -1)
    {
      switch (opt)
        {
          case 'i':
            interval = atoi(optarg);
            if (interval <= 0)
              {
                printf("psdump: invalid interval: %s\n", optarg);
                return EXIT_FAILURE;
              }
            break;
          case 'h':
            psdump_usage(argv[0]);
            return EXIT_SUCCESS;
          default:
            psdump_usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

  for (; ; )
    {
      /* Reuse the NSH builtin "ps" to print the task list. A failing
       * invocation is reported but does not abort the monitoring loop.
       */

      if (system("ps") < 0)
        {
          printf("psdump: run ps failed\n");
        }

      sleep(interval);
    }

  return EXIT_SUCCESS;
}
