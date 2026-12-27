/****************************************************************************
 * apps/builtin/exec_builtin.c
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

#include <spawn.h>
#include <fcntl.h>
#include <errno.h>
#include <nuttx/debug.h>

#include "builtin/builtin.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: exec_builtin
 *
 * Description:
 *   Executes builtin applications registered during 'make context' time.
 *   New application is run in a separate task context (and thread).
 *
 * Input Parameter:
 *   filename      - Name of the linked-in binary to be started.
 *   argv          - Argument list
 *   param         - Parameters for execute.
 *
 * Returned Value:
 *   This is an end-user function, so it follows the normal convention:
 *   Returns the PID of the exec'ed module.  On failure, it returns
 *   -1 (ERROR) and sets errno appropriately.
 *
 ****************************************************************************/

int exec_builtin(FAR const char *appname, FAR char * const *argv,
                 FAR const struct nsh_param_s *param)
{
  FAR const struct builtin_s *builtin;
  posix_spawnattr_t attr;
  posix_spawn_file_actions_t file_actions;
  struct sched_param sched;
  pid_t pid;
  int index;
  int ret;
#ifdef CONFIG_SCHED_PROCESS_GROUPS
  pid_t pgrp = param ? param->pgrp : 0;
#endif

  /* Verify that an application with this name exists */

  index = builtin_isavail(appname);
  if (index < 0)
    {
      ret = ENOENT;
      goto errout_with_errno;
    }

  /* Get information about the builtin */

  builtin = builtin_for_index(index);
  if (builtin == NULL)
    {
      ret = ENOENT;
      goto errout_with_errno;
    }

  /* Initialize attributes for task_spawn(). */

  ret = posix_spawnattr_init(&attr);
  if (ret != 0)
    {
      goto errout_with_errno;
    }

  ret = posix_spawn_file_actions_init(&file_actions);
  if (ret != 0)
    {
      goto errout_with_attrs;
    }

  /* Set the correct task size and priority */

  sched.sched_priority = builtin->priority;
  ret = posix_spawnattr_setschedparam(&attr, &sched);
  if (ret != 0)
    {
      goto errout_with_actions;
    }

  ret = posix_spawnattr_setstacksize(&attr, builtin->stacksize);
  if (ret != 0)
    {
      goto errout_with_actions;
    }

  ret = posix_spawnattr_setheapsize(&attr, builtin->heapsize);
  if (ret != 0)
    {
      goto errout_with_actions;
    }

  /* If robin robin scheduling is enabled, then set the scheduling policy
   * of the new task to SCHED_RR before it has a chance to run.
   */

#if CONFIG_RR_INTERVAL > 0
  ret = posix_spawnattr_setschedpolicy(&attr, SCHED_RR);
  if (ret != 0)
    {
      goto errout_with_actions;
    }

  ret = posix_spawnattr_setflags(&attr,
                                 POSIX_SPAWN_SETSCHEDPARAM |
                                 POSIX_SPAWN_SETSCHEDULER);
  if (ret != 0)
    {
      goto errout_with_actions;
    }

#else
  ret = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSCHEDPARAM);
  if (ret != 0)
    {
      goto errout_with_actions;
    }

#endif

#ifdef CONFIG_SCHED_PROCESS_GROUPS
  if (pgrp != 0)
    {
      short flags;

      posix_spawnattr_getflags(&attr, &flags);
      posix_spawnattr_setflags(&attr, flags | POSIX_SPAWN_SETPGROUP);
      posix_spawnattr_setpgroup(&attr, pgrp > 0 ? pgrp : 0);
    }
#endif

  if (param)
    {
      /* Apply prlimit overrides on top of the builtin defaults */

#ifndef CONFIG_NSH_DISABLE_PRLIMIT
      if (param->prlimit.used)
        {
          if (param->prlimit.priority)
            {
              sched_getparam(0, &sched);
              sched.sched_priority = param->prlimit.priority;
              ret = posix_spawnattr_setschedparam(&attr, &sched);
              if (ret != 0)
                {
                  goto errout_with_actions;
                }
            }

          if (param->prlimit.stacksize)
            {
              ret = posix_spawnattr_setstacksize(&attr,
                                                 param->prlimit.stacksize);
              if (ret != 0)
                {
                  goto errout_with_actions;
                }
            }

          if (param->prlimit.heapsize)
            {
              ret = posix_spawnattr_setheapsize(&attr,
                                                param->prlimit.heapsize);
              if (ret != 0)
                {
                  goto errout_with_actions;
                }
            }
        }
#endif

      /* Is input being redirected? */

      if (param->file_in)
        {
          /* Set up to close open redirfile and set to stdin (0) */

          ret = posix_spawn_file_actions_addopen(&file_actions, 0,
                                                 param->file_in,
                                                 param->oflags_in, 0);
          if (ret != 0)
            {
              serr("ERROR: posix_spawn_file_actions_addopen failed: %d\n",
                   ret);
              goto errout_with_actions;
            }
        }
#ifdef CONFIG_NSH_PIPELINE
      else if (param->fd_in != -1)
        {
          ret = posix_spawn_file_actions_adddup2(&file_actions,
                                                 param->fd_in, 0);
          if (ret != 0)
            {
              serr("ERROR: posix_spawn_file_actions_adddup2 failed: %d\n",
                   ret);
              goto errout_with_actions;
            }
        }
#endif

      /* Is output being redirected? */

      if (param->file_out)
        {
          /* Set up to close open redirfile and set to stdout (1) */

          ret = posix_spawn_file_actions_addopen(&file_actions, 1,
                                                 param->file_out,
                                                 param->oflags_out, 0644);
          if (ret != 0)
            {
              serr("ERROR: posix_spawn_file_actions_addopen failed: %d\n",
                   ret);
              goto errout_with_actions;
            }
        }
#ifdef CONFIG_NSH_PIPELINE
      else if (param->fd_out != -1)
        {
          ret = posix_spawn_file_actions_adddup2(&file_actions,
                                                 param->fd_out, 1);
          if (ret != 0)
            {
              serr("ERROR: posix_spawn_file_actions_adddup2 failed: %d\n",
                   ret);
              goto errout_with_actions;
            }
        }
#endif

      /* Is the error output being redirected? */

      if (param->file_err)
        {
          /* Set up to close open redirfile and set to stderr (2) */

          ret = posix_spawn_file_actions_addopen(&file_actions, 2,
                                                 param->file_err,
                                                 param->oflags_err, 0644);
          if (ret != 0)
            {
              serr("ERROR: posix_spawn_file_actions_addopen failed: %d\n",
                   ret);
              goto errout_with_actions;
            }
        }
      else if (param->fd_err != -1)
        {
          ret = posix_spawn_file_actions_adddup2(&file_actions,
                                                 param->fd_err, 2);
          if (ret != 0)
            {
              serr("ERROR: posix_spawn_file_actions_adddup2 failed: %d\n",
                   ret);
              goto errout_with_actions;
            }
        }
    }

#ifdef CONFIG_SCHED_PROCESS_GROUPS
again:
#endif

#ifdef CONFIG_LIBC_EXECFUNCS
  /* Load and execute the application. */

  ret = posix_spawn(&pid, builtin->name, &file_actions, &attr, argv, NULL);
  if (ret == EACCES)
    {
      goto errout_with_actions;
    }

  if (ret != 0 && builtin->main != NULL)
#endif
    {
      /* Start the built-in */

      pid = task_spawn(builtin->name, builtin->main, &file_actions,
                       &attr, argv ? &argv[1] : NULL, NULL);
      ret = pid < 0 ? -pid : 0;
    }

#ifdef CONFIG_SCHED_PROCESS_GROUPS
  if (ret == EPERM && pgrp > 0)
    {
      /* The process group has just ended: make a new one */

      pgrp = 0;
      posix_spawnattr_setpgroup(&attr, 0);
      goto again;
    }
#endif

  if (ret != 0)
    {
      serr("ERROR: task_spawn failed: %d\n", ret);
      goto errout_with_actions;
    }

  /* Free attributes and file actions.  Ignoring return values in the case
   * of an error.
   */

  /* Return the task ID of the new task if the task was successfully
   * started.  Otherwise, ret will be ERROR (and the errno value will
   * be set appropriately).
   */

  posix_spawn_file_actions_destroy(&file_actions);
  posix_spawnattr_destroy(&attr);
  return pid;

errout_with_actions:
  posix_spawn_file_actions_destroy(&file_actions);

errout_with_attrs:
  posix_spawnattr_destroy(&attr);

errout_with_errno:
  errno = ret;
  return ERROR;
}
