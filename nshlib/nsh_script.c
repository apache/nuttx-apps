/****************************************************************************
 * apps/nshlib/nsh_script.c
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

#include <fcntl.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nsh.h"
#include "nsh_console.h"

#include <system/readline.h>

#ifndef CONFIG_NSH_DISABLESCRIPT

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Room for $#, the number of positional parameters as a decimal string */

#define NSH_ARGCSTR_SIZE 12

/****************************************************************************
 * Private Data
 ****************************************************************************/

#ifdef CONFIG_ETC_ROMFS
static bool g_nsh_script_initialized;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#if defined(CONFIG_ETC_ROMFS) || defined(CONFIG_NSH_ROMFSRC)
static int nsh_script_redirect(FAR struct nsh_vtbl_s *vtbl,
                               int argc, FAR char **argv, bool log)
{
  uint8_t save[SAVE_SIZE];
  int fd = -1;
  int ret;

  if (CONFIG_NSH_SCRIPT_REDIRECT_PATH[0])
    {
      fd = open(CONFIG_NSH_SCRIPT_REDIRECT_PATH,
                O_WRONLY | O_CREAT | O_TRUNC, 0666);
      if (fd > 0)
        {
          nsh_redirect(vtbl, 0, fd, fd, save);
        }
    }

  ret = nsh_script(vtbl, argc, argv, log);
  if (CONFIG_NSH_SCRIPT_REDIRECT_PATH[0])
    {
      if (fd > 0)
        {
          nsh_undirect(vtbl, save);
        }
    }

  return ret;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nsh_script
 *
 * Description:
 *   Execute the NSH script at path.
 *
 ****************************************************************************/

int nsh_script(FAR struct nsh_vtbl_s *vtbl,
               int argc, FAR char **argv, bool log)
{
  FAR char *fullpath;
  FAR char *buffer;
#ifdef CONFIG_NSH_SCRIPT_POSITIONAL_ARGS
  FAR char **saveargv;
  FAR char *saveargcstr;
  FAR char *saveargstr;
  FAR char **args;
  FAR char *argcstr;
  FAR char *argstr;
  FAR char *str;
  size_t len;
  size_t n;
  int saveargc;
  int i;
#endif
  int savestream;
  int ret = ERROR;

  /* The path to the script may relative to the current working directory */

  fullpath = nsh_getfullpath(vtbl, argv[1]);
  if (!fullpath)
    {
      return ERROR;
    }

#ifdef CONFIG_NSH_SCRIPT_POSITIONAL_ARGS
  /* Copy the positional parameters ($0 = script path, $1.. = arguments).
   * The arguments of "source" point into the line buffer, which is
   * overwritten when the script lines are read.  The parameters do not
   * change while the script runs, so $* and $# are built here too, in the
   * same allocation: the pointers, the parameters, $* and then $#.
   */

  len = argc * sizeof(FAR char *) + 1 + NSH_ARGCSTR_SIZE;
  for (i = 1; i < argc; i++)
    {
      n = strlen(argv[i]) + 1;
      len += i > 1 ? 2 * n : n;
    }

  args = malloc(len);
  if (args == NULL)
    {
      nsh_freefullpath(fullpath);
      return ERROR;
    }

  str = (FAR char *)&args[argc];
  for (i = 1; i < argc; i++)
    {
      args[i - 1] = str;
      strcpy(str, argv[i]);
      str += strlen(str) + 1;
    }

  args[argc - 1] = NULL;

  argstr = str;
  *str = '\0';
  for (i = 2; i < argc; i++)
    {
      if (i > 2)
        {
          *str++ = ' ';
        }

      strcpy(str, argv[i]);
      str += strlen(str);
    }

  argcstr = str + 1;
  itoa(argc - 2, argcstr, 10);
#endif

  /* Get a reference to the common input buffer */

  buffer = nsh_linebuffer(vtbl);
  if (buffer)
    {
      /* Save the parent stream in case of nested script processing */

      savestream = vtbl->np.np_fd;

      /* Open the file containing the script */

      vtbl->np.np_fd = open(fullpath, O_RDONLY | O_CLOEXEC);
      if (vtbl->np.np_fd < 0)
        {
          if (log)
            {
              nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open", NSH_ERRNO);
            }

          /* Free the allocated path and parameters */

          nsh_freefullpath(fullpath);
#ifdef CONFIG_NSH_SCRIPT_POSITIONAL_ARGS
          free(args);
#endif

          /* Restore the parent script stream */

          vtbl->np.np_fd = savestream;
          return ERROR;
        }

#ifdef CONFIG_NSH_SCRIPT_POSITIONAL_ARGS
      /* Save the parent positional parameters and set the new ones */

      saveargc    = vtbl->np.np_argc;
      saveargv    = vtbl->np.np_argv;
      saveargcstr = vtbl->np.np_argcstr;
      saveargstr  = vtbl->np.np_argstr;
      vtbl->np.np_argc    = argc - 1;
      vtbl->np.np_argv    = args;
      vtbl->np.np_argcstr = argcstr;
      vtbl->np.np_argstr  = argstr;
#endif

      /* Loop, processing each command line in the script file (or
       * until an error occurs)
       */

      do
        {
#ifndef CONFIG_NSH_DISABLE_LOOPS
          /* Get the current file position.  This is used to control
           * looping.  If a loop begins in the next line, then this file
           * offset will be needed to locate the top of the loop in the
           * script file.  Note that lseek will return -1 on failure.
           */

          vtbl->np.np_foffs = lseek(vtbl->np.np_fd, 0, SEEK_CUR);
          vtbl->np.np_loffs = 0;

          if (vtbl->np.np_foffs < 0 && log)
            {
              nsh_error(vtbl, g_fmtcmdfailed, "loop", "lseek", NSH_ERRNO);
            }
#endif

          /* Now read the next line from the script file */

          ret = readline_fd(buffer, LINE_MAX, vtbl->np.np_fd, -1);
          if (ret >= 0)
            {
              /* Parse process the command.  NOTE:  this is recursive...
               * we got to cmd_source via a call to nsh_parse.  So some
               * considerable amount of stack may be used.
               */

              if ((vtbl->np.np_flags & NSH_PFLAG_SILENT) == 0)
                {
                  nsh_output(vtbl, "%s", buffer);
                }

              if (vtbl->np.np_flags & NSH_PFLAG_IGNORE)
                {
                  nsh_parse(vtbl, buffer);
                }
              else
                {
                  ret = nsh_parse(vtbl, buffer);
                }
            }
        }
      while (ret >= 0);

      /* Close the script file */

      close(vtbl->np.np_fd);

      /* Restore the parent script stream and positional parameters */

      vtbl->np.np_fd      = savestream;
#ifdef CONFIG_NSH_SCRIPT_POSITIONAL_ARGS
      vtbl->np.np_argc    = saveargc;
      vtbl->np.np_argv    = saveargv;
      vtbl->np.np_argcstr = saveargcstr;
      vtbl->np.np_argstr  = saveargstr;
#endif
    }

  /* Free the allocated path and parameters */

  nsh_freefullpath(fullpath);
#ifdef CONFIG_NSH_SCRIPT_POSITIONAL_ARGS
  free(args);
#endif
  return ret;
}

/****************************************************************************
 * Name: nsh_sysinitscript
 *
 * Description:
 *   Attempt to execute the configured system initialization script. This
 *   script should be executed once when NSH starts.
 *
 ****************************************************************************/

#ifdef CONFIG_ETC_ROMFS
int nsh_sysinitscript(FAR struct nsh_vtbl_s *vtbl)
{
  FAR char *argv[] =
  {
    "sysinit",
    NSH_SYSINITPATH,
    NULL
  };

  /* Since most existing systems only use the NSH_INITPATH script file.
   * Do not log error output for a missing NSH_SYSINITPATH script file.
   */

  return nsh_script_redirect(vtbl, 2, argv, false);
}
#endif

/****************************************************************************
 * Name: nsh_initscript
 *
 * Description:
 *   Attempt to execute the configured initialization script.  This script
 *   should be executed once when NSH starts.  nsh_initscript is idempotent
 *   and may, however, be called multiple times (the script will be executed
 *   once.
 *
 ****************************************************************************/

#ifdef CONFIG_ETC_ROMFS
int nsh_initscript(FAR struct nsh_vtbl_s *vtbl)
{
  bool already;
  int ret = OK;

  /* Atomic test and set of the g_nsh_script_initialized flag */

  sched_lock();
  already                  = g_nsh_script_initialized;
  g_nsh_script_initialized = true;
  sched_unlock();

  /* If we have not already executed the init script, then do so now */

  if (!already)
    {
      FAR char *argv[] =
      {
        "init",
        NSH_INITPATH,
        NULL
      };

      ret = nsh_script_redirect(vtbl, 2, argv, true);
#ifndef CONFIG_NSH_DISABLESCRIPT
      /* Reset the option flags */

      vtbl->np.np_flags = NSH_NP_SET_OPTIONS_INIT;
#endif
    }

  return ret;
}

/****************************************************************************
 * Name: nsh_loginscript
 *
 * Description:
 *   Attempt to execute the configured login script.  This script
 *   should be executed when each NSH session starts.
 *
 ****************************************************************************/

#ifdef CONFIG_NSH_ROMFSRC
int nsh_loginscript(FAR struct nsh_vtbl_s *vtbl)
{
  FAR char *argv[] =
  {
    "login",
    NSH_RCPATH,
    NULL
  };

  return nsh_script_redirect(vtbl, 2, argv, true);
}
#endif
#endif /* CONFIG_ETC_ROMFS */

#endif /* CONFIG_NSH_DISABLESCRIPT */
