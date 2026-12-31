/****************************************************************************
 * apps/testing/fs/settings/settings_main.c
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

#include <sys/param.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "system/settings.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define SETTINGSFILE CONFIG_LIBC_TMPDIR "/settings_test.txt"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static FAR const char * const g_strings[] =
{
  "hello", "/dev/ttyS0", "/etc/app.conf", "1234abc", "1.5v", "10.0.0.x", ""
};

static int g_nerrors;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void check(FAR const char *name, bool ok)
{
  printf("%s: %s\n", name, ok ? "OK" : "FAILED");
  if (!ok)
    {
      g_nerrors++;
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  char value[CONFIG_SYSTEM_SETTINGS_VALUE_SIZE];
  char key[8];
  double f = 0;
  int n = 0;
  int i;

  unlink(SETTINGSFILE);
  settings_init();
  settings_setstorage(SETTINGSFILE, STORAGE_TEXT);

  for (i = 0; i < nitems(g_strings); i++)
    {
      snprintf(key, sizeof(key), "str%d", i);
      settings_create(key, SETTING_STRING, g_strings[i]);
    }

  settings_create("int", SETTING_INT, -42);
  settings_create("float", SETTING_FLOAT, 2.5);
  settings_sync(true);

  /* Start again with an empty map and load the file */

  settings_init();
  settings_setstorage(SETTINGSFILE, STORAGE_TEXT);

  for (i = 0; i < nitems(g_strings); i++)
    {
      snprintf(key, sizeof(key), "str%d", i);
      memset(value, 0, sizeof(value));
      if (settings_get(key, SETTING_STRING, value, sizeof(value)) < 0)
        {
          strlcpy(value, "<lost>", sizeof(value));
        }

      printf("  \"%s\" -> \"%s\"\n", g_strings[i], value);
      check(key, strcmp(value, g_strings[i]) == 0);
    }

  check("int", settings_get("int", SETTING_INT, &n) >= 0 && n == -42);
  check("float", settings_get("float", SETTING_FLOAT, &f) >= 0 && f == 2.5);

  settings_clear();
  unlink(SETTINGSFILE);

  printf("settings test: %d errors\n", g_nerrors);
  return g_nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
