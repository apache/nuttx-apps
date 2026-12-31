/****************************************************************************
 * apps/testing/fs/inifile/inifile_main.c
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

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fsutils/inifile.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define INIFILE CONFIG_LIBC_TMPDIR "/inifile_test.ini"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_content[] =
  "; Test file\n"
  "[net]\n"
  "addr=10.0.0.2\n"
  "\n"
  "; The port, after a blank line\n"
  "port=8080\n"
  "\n"
  "[log]\n"
  "\n"
  "level=3\n"
  "\n"
  "\n"
  "file=/tmp/log";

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
  INIHANDLE handle;
  FAR FILE *stream;
  FAR char *str;

  stream = fopen(INIFILE, "w");
  if (stream == NULL)
    {
      printf("ERROR: cannot create %s\n", INIFILE);
      return EXIT_FAILURE;
    }

  fputs(g_content, stream);
  fclose(stream);

  handle = inifile_initialize(INIFILE);
  if (handle == NULL)
    {
      printf("ERROR: inifile_initialize() failed\n");
      unlink(INIFILE);
      return EXIT_FAILURE;
    }

  str = inifile_read_string(handle, "net", "addr", "none");
  check("first variable", str != NULL && strcmp(str, "10.0.0.2") == 0);
  inifile_free_string(str);

  check("variable after a blank line",
        inifile_read_integer(handle, "net", "port", -1) == 8080);
  check("blank line after the section header",
        inifile_read_integer(handle, "log", "level", -1) == 3);

  str = inifile_read_string(handle, "log", "file", "none");
  check("last line without a newline",
        str != NULL && strcmp(str, "/tmp/log") == 0);
  inifile_free_string(str);

  check("variable of another section",
        inifile_read_integer(handle, "net", "level", -1) == -1);
  check("missing variable",
        inifile_read_integer(handle, "log", "none", -1) == -1);
  check("missing section",
        inifile_read_integer(handle, "none", "port", -1) == -1);

  inifile_uninitialize(handle);
  unlink(INIFILE);

  printf("inifile test: %d errors\n", g_nerrors);
  return g_nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
