/****************************************************************************
 * apps/nshlib/nsh_miniparse.c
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

#include <assert.h>
#include <string.h>

#include "nsh.h"
#include "nsh_console.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Characters that separate the arguments */

static const char g_token_separator[] = " \t\n";

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nsh_parse
 *
 * Description:
 *   Run one line as one command: split it in place at white space and pass
 *   the arguments to nsh_execute().
 *
 * Returned Value:
 *   OK if the command succeeded, ERROR otherwise.
 *
 ****************************************************************************/

int nsh_parse(FAR struct nsh_vtbl_s *vtbl, FAR char *cmdline)
{
  FAR char *argv[MAX_ARGV_ENTRIES];
  FAR char *saveptr;
  FAR char *token;
  int argc = 0;

  /* -1: no redirection */

  struct nsh_param_s param =
    {
      .fd_in  = -1,
      .fd_out = -1,
      .fd_err = -1,
    };

  DEBUGASSERT(vtbl != NULL && cmdline != NULL);

  /* strtok_r() skips repeated separators, so an empty line gives no
   * argument.  Leave room for the NULL terminator.
   */

  token = strtok_r(cmdline, g_token_separator, &saveptr);
  while (token != NULL && argc < MAX_ARGV_ENTRIES - 1)
    {
      argv[argc++] = token;
      token = strtok_r(NULL, g_token_separator, &saveptr);
    }

  argv[argc] = NULL;

  if (argc == 0)
    {
      return OK;
    }

  return nsh_execute(vtbl, argc, argv, &param);
}
