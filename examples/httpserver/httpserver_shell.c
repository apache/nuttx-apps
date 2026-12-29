/****************************************************************************
 * apps/examples/httpserver/httpserver_shell.c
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
#include <pty.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nshlib/nshlib.h"

#include "httpserver.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Only one shell at a time, to limit the memory in use.  This is the task
 * of its server: if it is killed, another one can open a shell.
 */

static pid_t g_busy;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: shell_start
 *
 * Description:
 *   Start NSH in a pseudo-terminal.  It ends by itself when the other side
 *   of the terminal is closed.
 *
 * Returned Value:
 *   The other side of the terminal, or -1.
 *
 ****************************************************************************/

static int shell_start(void)
{
  posix_spawn_file_actions_t actions;
  posix_spawnattr_t attr;
  struct sched_param param;
  sigset_t set;
  char name[32];
  int pid = -1;
  int fd;

  fd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (fd < 0)
    {
      return -1;
    }

  /* A command that does not read must not stop the server */

  if (grantpt(fd) < 0 || unlockpt(fd) < 0 ||
      ptsname_r(fd, name, sizeof(name)) != 0 ||
      fcntl(fd, F_SETFL, O_RDWR | O_NONBLOCK) < 0)
    {
      close(fd);
      return -1;
    }

  posix_spawn_file_actions_init(&actions);
  posix_spawnattr_init(&attr);
  param.sched_priority = CONFIG_EXAMPLES_HTTPSERVER_PRIORITY;
  sigemptyset(&set);

  if (posix_spawn_file_actions_addopen(&actions, 0, name, O_RDWR, 0) == 0 &&
      posix_spawn_file_actions_adddup2(&actions, 0, 1) == 0 &&
      posix_spawn_file_actions_adddup2(&actions, 0, 2) == 0 &&
      posix_spawnattr_setschedparam(&attr, &param) == 0 &&
      posix_spawnattr_setsigmask(&attr, &set) == 0 &&
      posix_spawnattr_setstacksize(&attr,
        CONFIG_EXAMPLES_HTTPSERVER_SHELL_STACKSIZE) == 0 &&
      posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSCHEDPARAM |
                               POSIX_SPAWN_SETSIGMASK) == 0)
    {
      pid = task_spawn("webshell", nsh_consolemain, &actions, &attr, NULL,
                       NULL);
    }

  posix_spawnattr_destroy(&attr);
  posix_spawn_file_actions_destroy(&actions);

  if (pid < 0)
    {
      close(fd);
      return -1;
    }

  return fd;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: shell_handler
 *
 * Description:
 *   Connect a WebSocket to a shell.  The bytes are the same as in a serial
 *   console, in both directions.
 *
 ****************************************************************************/

int shell_handler(FAR struct http_request_s *req, enum http_event_e event,
                  FAR struct http_response_s *resp)
{
#ifdef CONFIG_SCHED_CHILD_STATUS
  struct sigaction act;
#endif
  ssize_t ret;

  switch (event)
    {
      case HTTP_EVENT_OPEN:
        if (g_busy == getpid())
          {
            return 503;
          }

#ifdef CONFIG_SCHED_CHILD_STATUS
        /* Nobody waits for the end of the shell */

        memset(&act, 0, sizeof(act));
        act.sa_handler = SIG_IGN;
        act.sa_flags   = SA_NOCLDWAIT;
        sigaction(SIGCHLD, &act, NULL);
#endif

        req->fd = shell_start();
        if (req->fd < 0)
          {
            return 503;
          }

        g_busy = getpid();
        break;

      case HTTP_EVENT_MORE:
      case HTTP_EVENT_FINAL:

        /* As in a serial port, what does not fit is lost */

        write(req->fd, req->data, req->len);
        break;

      case HTTP_EVENT_READY:
        ret = read(req->fd, resp->buffer, resp->buflen);
        if (ret > 0)
          {
            resp->body = resp->buffer;
            resp->len  = ret;
          }
        else if (ret == 0 || errno != EAGAIN)
          {
            return 1000;           /* The shell ended */
          }
        break;

      default:
        if (req->fd >= 0)
          {
            close(req->fd);
            g_busy = 0;
          }
        break;
    }

  return 0;
}
