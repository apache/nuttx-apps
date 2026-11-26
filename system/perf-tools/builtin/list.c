/****************************************************************************
 * apps/system/perf-tools/builtin/list.c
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

#include <stdio.h>
#include <string.h>

#include "builtin.h"
#include "event.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char list_usage[] = "perf list [hw|sw|cache]";

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void default_print_start(void)
{
  printf("List of pre-defined events (to be used in -e):\n\n");
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int cmd_list(int argc, FAR const char **argv)
{
  char *type = NULL;

  if (argc > 1)
    {
      type = (char *)argv[1];
    }
  else
    {
      default_print_start();
      print_hw_events();
      print_sw_events();
      print_hwcache_events();
      return 0;
    }

  if (strcmp(type, "hw") == 0 ||
      strcmp(type, "hardware") == 0)
    {
      default_print_start();
      print_hw_events();
    }
  else if (strcmp(type, "sw") == 0 ||
           strcmp(type, "software") == 0)
    {
      default_print_start();
      print_sw_events();
    }
  else if (strcmp(type, "cache") == 0)
    {
      default_print_start();
      print_hwcache_events();
    }
  else
    {
      printf("\n Usage: %s\n\n", list_usage);
    }

  return 0;
}
