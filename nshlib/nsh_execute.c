/****************************************************************************
 * apps/nshlib/nsh_execute.c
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

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#include <nuttx/lib/lib.h>
#include <nuttx/version.h>

#include "nsh.h"
#include "nsh_console.h"

/****************************************************************************
 * Public Data
 ****************************************************************************/

/* If NuttX versioning information is available, Include that information
 * in the NSH greeting.
 */

#if CONFIG_VERSION_MAJOR != 0 || CONFIG_VERSION_MINOR != 0
const char g_nshgreeting[]       =
  "\nNuttShell (NSH) NuttX-" CONFIG_VERSION_STRING "\n";
#else
const char g_nshgreeting[]       = "\nNuttShell (NSH)\n";
#endif

/* Fixed Message of the Day (MOTD) */

#if defined(CONFIG_NSH_MOTD) && !defined(CONFIG_NSH_PLATFORM_MOTD)
const char g_nshmotd[]           = CONFIG_NSH_MOTD_STRING;
#endif

/* Telnet login prompts */

#ifdef CONFIG_NSH_LOGIN
#if defined(CONFIG_NSH_TELNET_LOGIN) && defined(CONFIG_NSH_TELNET)
const char g_telnetgreeting[]    =
  "\nWelcome to NuttShell(NSH) Telnet Server...\n";
#endif
const char g_userprompt[]        = "login: ";
const char g_passwordprompt[]    = "password: ";
const char g_loginsuccess[]      = "\nUser Logged-in!\n";
const char g_badcredentials[]    = "\nInvalid username or password\n";
const char g_badidentity[]       = "\nUnknown user identity\n";
const char g_loginfailure[]      = "Login failed!\n";
#endif

/* Common, message formats */

const char g_fmtsyntax[]         = "nsh: %s: syntax error\n";
const char g_fmtargrequired[]    = "nsh: %s: missing required argument(s)\n";
const char g_fmtnomatching[]     = "nsh: %s: no matching %s\n";
const char g_fmtarginvalid[]     = "nsh: %s: argument invalid\n";
const char g_fmtargrange[]       = "nsh: %s: value out of range\n";
const char g_fmtcmdnotfound[]    = "nsh: %s: command not found\n";
const char g_fmtnosuch[]         = "nsh: %s: no such %s: %s\n";
const char g_fmttoomanyargs[]    = "nsh: %s: too many arguments\n";
const char g_fmtdeepnesting[]    = "nsh: %s: nesting too deep\n";
const char g_fmtcontext[]        = "nsh: %s: not valid in this context\n";
#ifdef CONFIG_NSH_STRERROR
const char g_fmtcmdfailed[]      = "nsh: %s: %s failed: %s\n";
#else
const char g_fmtcmdfailed[]      = "nsh: %s: %s failed: %d\n";
#endif
const char g_fmtcmdoutofmemory[] = "nsh: %s: out of memory\n";
const char g_fmtinternalerror[]  = "nsh: %s: Internal error\n";
const char g_fmtsignalrecvd[]    = "nsh: %s: Interrupted by signal\n";

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: nsh_saveresult
 ****************************************************************************/

int nsh_saveresult(FAR struct nsh_vtbl_s *vtbl, int status)
{
  struct nsh_parser_s *np = &vtbl->np;
  bool result = status != 0;

#ifndef CONFIG_NSH_DISABLESCRIPT
#ifndef CONFIG_NSH_DISABLE_LOOPS
  /* Check if we are waiting for the condition associated with a while
   * token.
   *
   *   while <test-cmd>; do <cmd-sequence>; done
   *
   *  Execute <cmd-sequence> as long as <test-cmd> has an exit status of
   *  zero.
   */

  if (np->np_lpstate[np->np_lpndx].lp_state == NSH_LOOP_WHILE)
    {
      np->np_status = 0;
      np->np_lpstate[np->np_lpndx].lp_enable = (result == OK);
      return OK;
    }

  /* Check if we are waiting for the condition associated with an until
   * token.
   *
   *   until <test-cmd>; do <cmd-sequence>; done
   *
   *  Execute <cmd-sequence> as long as <test-cmd> has a non-zero exit
   * status.
   */

  else if (np->np_lpstate[np->np_lpndx].lp_state == NSH_LOOP_UNTIL)
    {
      np->np_status = 0;
      np->np_lpstate[np->np_lpndx].lp_enable = (result != OK);
      return OK;
    }
  else
#endif

#ifndef CONFIG_NSH_DISABLE_ITEF
  /* Check if we are waiting for the condition associated with an if token */

  if (np->np_iestate[np->np_iendx].ie_state == NSH_ITEF_IF)
    {
      np->np_status = 0;
      np->np_iestate[np->np_iendx].ie_ifcond =
        np->np_iestate[np->np_iendx].ie_inverted ^ result;
      return OK;
    }
  else
#endif
#endif
    {
      np->np_status = status;
      return result ? ERROR : OK;
    }
}

/****************************************************************************
 * Name: nsh_waitpid
 *
 * Description:
 *   Wait for a program in the foreground.  NSH has no command that continues
 *   a stopped program.  So if Ctrl-Z stops the program, continue its process
 *   group and wait again.  SIGSTOP still stops it.
 *
 ****************************************************************************/

#if defined(CONFIG_SCHED_PROCESS_GROUPS) && defined(CONFIG_SCHED_WAITPID)
int nsh_waitpid(pid_t pid, FAR int *status)
{
  pid_t pgrp;
  int ret;

  for (; ; )
    {
      ret = waitpid(pid, status, WUNTRACED);
      if (ret > 0 && WIFSTOPPED(*status) && WSTOPSIG(*status) != SIGSTOP)
        {
          pgrp = getpgid(pid);
          if (pgrp > 0)
            {
              kill(-pgrp, SIGCONT);
            }
        }
      else if (ret >= 0 || errno != EINTR)
        {
          /* EINTR: Ctrl-Z also reached a shell that runs a script */

          return ret;
        }
    }
}
#endif

/****************************************************************************
 * Name: nsh_execute
 ****************************************************************************/

int nsh_execute(FAR struct nsh_vtbl_s *vtbl, int argc, FAR char *argv[],
                FAR const struct nsh_param_s *param)
{
  int fd_out = STDOUT_FILENO;
  int fd_err = STDERR_FILENO;
  int fd_in = STDIN_FILENO;
  int ret;

#ifdef CONFIG_SCHED_PROCESS_GROUPS
  struct nsh_param_s newpgrp;

  /* A shell with a terminal gives it to the program.  The terminal belongs
   * to a process group, so a program that is not in a pipeline also gets a
   * process group: then tcgetpgrp() is getpgrp() in the program.
   */

  if (vtbl->isctty && param->pgrp == 0)
    {
      newpgrp      = *param;
      newpgrp.pgrp = -1;
      param        = &newpgrp;
    }
#endif

#ifndef CONFIG_NSH_DISABLESCRIPT
  if ((vtbl->np.np_flags & NSH_PFLAG_SILENT) == 0)
    {
      char buf[LINE_MAX];
      int off = snprintf(buf, sizeof(buf), "+");

      for (ret = 0; ret < argc && off < (int)sizeof(buf) - 1; ret++)
        {
          off += snprintf(buf + off, sizeof(buf) - off, " %s", argv[ret]);
        }

      nsh_error(vtbl, "%s\n", buf);
    }
#endif

  /* DO NOT CHANGE THE ORDERING OF THE FOLLOWING STEPS
   *
   * They must work as follows:
   *
   * 1. Load a file from file system if possible.  An external command on a
   *    file system with the provided name (and on the defined PATH) takes
   *    precedence over any other source of a command by that name.  This
   *    allows the user to replace a built-in command with a command on a`
   *    file system
   *
   * 2. If not, run a built-in application of that name if possible.  A
   *    built-in application will take precedence over any NSH command.
   *
   * 3. If not, run an NSH command line command if possible.
   *
   * 4. If not, report that the command was not found.
   */

  /* Does this command correspond to a built-in command?
   * nsh_builtin() returns:
   *
   *   -1 (ERROR)  if the application task corresponding to 'argv[0]' could
   *               not be started (possibly because it does not exist).
   *    0 (OK)     if the application task corresponding to 'argv[0]' was
   *               and successfully started.  If CONFIG_SCHED_WAITPID is
   *               defined, this return value also indicates that the
   *               application returned successful status (EXIT_SUCCESS)
   *   >0          If CONFIG_SCHED_WAITPID is defined, the application
   *               task was spawned successfully and returned this non-zero
   *               exit status.
   *
   * Note the priority is not effected by nice-ness.
   */

#if defined(CONFIG_NSH_BUILTIN_APPS) && !defined(CONFIG_NSH_BUILTIN_AS_COMMAND)
  ret = nsh_builtin(vtbl, argv[0], argv, param);
  if (ret >= 0)
    {
      /* nsh_builtin() returned 0 or an exit status.  This means that the
       * built-in command was successfully started (although it may not
       * have ran successfully).  So certainly it is not an NSH command.
       */

      /* Save the exit status:  success if 0 */

      return nsh_saveresult(vtbl, ret);
    }

  /* No, not a built in command (or, at least, we were unable to start a
   * built-in command of that name). Maybe it is a built-in application
   * or an NSH command.
   */

#endif

  /* Does this command correspond to an application filename?
   * nsh_fileapp() returns:
   *
   *   -1 (ERROR)  if the application task corresponding to 'argv[0]' could
   *               not be started (possibly because it doesn not exist).
   *    0 (OK)     if the application task corresponding to 'argv[0]' was
   *               and successfully started.  If CONFIG_SCHED_WAITPID is
   *               defined, this return value also indicates that the
   *               application returned successful status (EXIT_SUCCESS)
   *   >0          If CONFIG_SCHED_WAITPID is defined, the application
   *               task was spawned successfully and returned this non-zero
   *               exit status.
   *
   * Note the priority is not effected by nice-ness.
   */

#ifdef CONFIG_NSH_FILE_APPS
  ret = nsh_fileapp(vtbl, argv[0], argv, param);
  if (ret >= 0)
    {
      /* nsh_fileapp() returned 0 or an exit status.  This means that the
       * built-in command was successfully started (although it may not
       * have ran successfully).  So certainly it is not an NSH command.
       */

      /* Save the exit status:  success if 0 */

      return nsh_saveresult(vtbl, ret);
    }

  /* No, not a file name command (or, at least, we were unable to start a
   * program of that name). Treat it like an NSH command.
   */

#endif

  /* Handle the case where the command is executed in background.
   * However is app is to be started as built-in new process will
   * be created anyway, so skip this step.
   */

#ifndef CONFIG_NSH_DISABLEBG
  if (vtbl->np.np_bg)
    {
      FAR char *sh_argv[4];
      FAR char *sh_cmd = "sh";
      FAR char *sh_arg2;

      DEBUGASSERT(strncmp(argv[0], sh_cmd, 3) != 0);

      sh_arg2 = lib_get_tempbuffer(LINE_MAX);
      if (sh_arg2 == NULL)
        {
          nsh_error(vtbl, g_fmtcmdoutofmemory, sh_cmd);
          ret = -errno;
          goto close_redir;
        }

      sh_arg2[0] = '\0';

      for (ret = 0; ret < argc; ret++)
        {
          strlcat(sh_arg2, argv[ret], LINE_MAX);

          if (ret < argc - 1)
            {
              strcat(sh_arg2, " ");
            }
        }

      sh_argv[0] = sh_cmd;
      sh_argv[1] = "-c";
      sh_argv[2] = sh_arg2;
      sh_argv[3] = NULL;

      /* np.np_bg still there, try use nsh_builtin or nsh_fileapp to
       * dispatch the background by sh -c ""
       */

      ret = nsh_execute(vtbl, 4, sh_argv, param);
      lib_put_tempbuffer(sh_arg2);
      return ret;
    }
  else
#endif
    {
      uint8_t save[SAVE_SIZE];
      bool redirected;

      /* Redirected output? */

      if (vtbl->np.np_redir_out)
        {
          if (param->file_out)
            {
              /* Open the redirection file.  This file will eventually
               * be closed by a call to either nsh_release (if the command
               * is executed in the background) or by nsh_undirect if the
               * command is executed in the foreground.
               */

              fd_out = open(param->file_out, param->oflags_out, 0666);
              if (fd_out < 0)
                {
                  nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open",
                            NSH_ERRNO);
                  ret = errno;
                  goto close_redir;
                }
            }
          else
            {
              fd_out = param->fd_out;
            }
        }

      /* Redirected input? */

      if (vtbl->np.np_redir_in)
        {
          if (param->file_in)
            {
              /* Open the redirection file.  This file will eventually
               * be closed by a call to either nsh_release (if the command
               * is executed in the background) or by nsh_undirect if the
               * command is executed in the foreground.
               */

              fd_in = open(param->file_in, param->oflags_in, 0);
              if (fd_in < 0)
                {
                  nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open",
                            NSH_ERRNO);
                  ret = errno;
                  goto close_redir;
                }
            }
          else
            {
              fd_in = param->fd_in;
            }
        }

      /* Redirected error output? */

      if (vtbl->np.np_redir_err)
        {
          if (param->file_err)
            {
              /* 2> file: Open the redirection file for stderr */

              fd_err = open(param->file_err, param->oflags_err, 0666);
              if (fd_err < 0)
                {
                  nsh_error(vtbl, g_fmtcmdfailed, argv[0], "open",
                            NSH_ERRNO);
                  return nsh_saveresult(vtbl, true);
                }
            }
          else
            {
              /* 2>&1: redirect stderr to current stdout fd */

              fd_err = fd_out;
            }
        }

      /* Handle redirection of stdin/stdout/stderr file descriptor */

      redirected = vtbl->np.np_redir_out || vtbl->np.np_redir_in ||
                   vtbl->np.np_redir_err;
      if (redirected)
        {
          nsh_redirect(vtbl, fd_in, fd_out, fd_err, save);
        }

      /* Then execute the command in "foreground" -- i.e., while the user
       * waits for the next prompt.  nsh_command will return:
       *
       * -1 (ERROR) if the command was unsuccessful
       *  0 (OK)     if the command was successful
       */

      ret = nsh_command(vtbl, argc, argv);

      /* Restore the original output.  Undirect will close the redirection
       * file descriptor.  Do not test the np_redir_* flags again: a script
       * ("source") parses its lines with this vtbl, which clears them.
       */

      if (redirected)
        {
          nsh_undirect(vtbl, save);
          fd_out = -1;
          fd_in = -1;
        }
    }

close_redir:

  /* Closing fds opened for redirection if necessary */

  if (fd_out > STDOUT_FILENO)
    {
      close(fd_out);
    }

  if (fd_in > STDIN_FILENO)
    {
      close(fd_in);
    }

  /* Return success if the command succeeded (or at least, starting of the
   * command task succeeded).
   */

  return nsh_saveresult(vtbl, ret != OK);
}
