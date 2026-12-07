/****************************************************************************
 * apps/system/lockstat/lockstat_main.c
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

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <nuttx/lock_stat.h>

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void lockstat_usage(void)
{
  printf("Usage: lockstat [-n <count>] [-r] [-v] [-h]\n"
         "  (no option)  Dump top locks, violations and deadlock check\n"
         "  -n <count>   Dump the top <count> locks by wait time\n"
         "  -r           Reset all collected statistics\n"
         "  -v           List violations and run deadlock check\n"
         "  -h           Show this help\n");
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int option;

  /* No arguments: show a full overview. */

  if (argc == 1)
    {
      lock_stat_dump(10);
      lock_stat_dump_violations();
      lock_stat_check_deadlock();
      return EXIT_SUCCESS;
    }

  while ((option = getopt(argc, argv, "n:rvh")) != ERROR)
    {
      switch (option)
        {
          case 'n':
            lock_stat_dump(atoi(optarg));
            break;

          case 'r':
            lock_stat_reset();
            printf("lockstat: statistics reset\n");
            break;

          case 'v':
            lock_stat_dump_violations();
            lock_stat_check_deadlock();
            break;

          case 'h':
            lockstat_usage();
            break;

          case '?':
          default:
            lockstat_usage();
            return EXIT_FAILURE;
        }
    }

  return EXIT_SUCCESS;
}
