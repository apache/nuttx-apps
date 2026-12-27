/****************************************************************************
 * apps/nshlib/nsh_system.c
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

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <assert.h>

#include "nsh.h"
#include "nsh_console.h"

/****************************************************************************
 * Static Functions
 ****************************************************************************/

static int nsh_system_(int argc, FAR char *argv[], int isctty)
{
  FAR struct console_stdio_s *pstate;
  int ret;

#ifdef CONFIG_SCHED_PROCESS_GROUPS
  /* The parent put this shell into a process group of its own, or the
   * process group is in the foreground, or the shell cannot reach the
   * terminal (nsh_ioctl() uses stdout): another shell takes care of the
   * terminal.  If this shell is not interactive, it leaves the terminal and
   * the process group as they are, so that Ctrl-C ends all the programs.
   */

  if (isctty && (argc > 1 || !isatty(STDIN_FILENO)) &&
      (getpgrp() != getpgid(getppid()) ||
       getpgrp() == tcgetpgrp(STDOUT_FILENO) ||
       !isatty(STDOUT_FILENO)))
    {
      isctty = false;
    }
#endif

  pstate = nsh_newconsole(isctty);
  DEBUGASSERT(pstate != NULL);

  /* At its prompt an interactive shell is not the foreground process, so
   * that Ctrl-C and Ctrl-Z do not end or stop it.
   */

  if (isctty && argc < 2)
    {
      nsh_ioctl(&pstate->cn_vtbl, TIOCNOTTY, 0);
    }

  /* Execute the session */

  ret = nsh_session(pstate, NSH_LOGIN_NONE, argc, argv);

  /* Exit upon return */

  nsh_exit(&pstate->cn_vtbl, ret);
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nsh_system
 *
 * Description:
 *   This is the NSH-specific implementation of the standard system()
 *   command.
 *
 *   NOTE: This assumes that other NSH instances have previously ran and so
 *   common NSH logic is already initialized.
 *
 * Input Parameters:
 *   Standard task start-up arguments.  Expects argc == 2 with argv[1] being
 *   the command to execute
 *
 * Returned Values:
 *   EXIT_SUCCESS or EXIT_FAILURE
 *
 ****************************************************************************/

int nsh_system(int argc, FAR char *argv[])
{
  return nsh_system_(argc, argv, false);
}

/****************************************************************************
 * Name: nsh_system_ctty
 *
 * Description:
 *   This is the NSH-specific implementation of the standard system()
 *   command.
 *
 *   NOTE:
 *   This difference with nsh_system: newconsole set isctty true
 *
 * Input Parameters:
 *   Standard task start-up arguments.  Expects argc == 2 with argv[1] being
 *   the command to execute
 *
 * Returned Values:
 *   EXIT_SUCCESS or EXIT_FAILURE
 *
 ****************************************************************************/

int nsh_system_ctty(int argc, FAR char *argv[])
{
  return nsh_system_(argc, argv, true);
}
