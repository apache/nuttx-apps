/****************************************************************************
 * apps/testing/net/webclient/webclient_server.c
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

#include <sys/socket.h>
#include <sys/un.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <errno.h>
#include <poll.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>

#include "webclient_test.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_server_connect
 *
 * Description:
 *   Connect to the server itself, so that its accept() returns.
 *
 ****************************************************************************/

static void wct_server_connect(FAR struct wct_server_s *server)
{
  int fd = socket(server->addr.ss_family, SOCK_STREAM, 0);

  connect(fd, (FAR struct sockaddr *)&server->addr, server->addrlen);
  close(fd);
}

/****************************************************************************
 * Name: wct_server_request
 *
 * Description:
 *   Read a complete request, with its body.  False at the end of the
 *   connection.
 *
 ****************************************************************************/

static bool wct_server_request(FAR struct wct_server_s *server, int fd)
{
  FAR char *begin = server->requests + server->requestslen;
  FAR char *end = NULL;
  FAR char *length;
  size_t want = 0;
  ssize_t ret;

  do
    {
      size_t room = sizeof(server->requests) - 1 - server->requestslen;

      /* Byte for byte, to leave what comes after the request */

      ret = recv(fd, server->requests + server->requestslen,
                 room > 0 ? 1 : 0, 0);
      if (ret <= 0)
        {
          return false;
        }

      server->requestslen += ret;
      server->requests[server->requestslen] = '\0';
      if (end == NULL)
        {
          end = strstr(begin, "\r\n\r\n");
          if (end != NULL)
            {
              end   += 4;
              length = strstr(begin, "Content-Length: ");
              if (length != NULL)
                {
                  want = strtoul(length + 16, NULL, 10);
                }
            }
        }
    }
  while (end == NULL ||
         server->requests + server->requestslen < end + want);

  return true;
}

/****************************************************************************
 * Name: wct_server_answer
 ****************************************************************************/

static void wct_server_answer(FAR struct wct_server_s *server, int fd,
                              FAR const struct wct_answer_s *answer)
{
  size_t offset = 0;

  while (offset < answer->len)
    {
      size_t len = answer->len - offset;
      ssize_t ret;

      if (server->piece != 0 && len > server->piece)
        {
          len = server->piece;
        }

      ret = send(fd, answer->data + offset, len, 0);
      if (ret <= 0)
        {
          break;
        }

      offset += ret;
    }
}

/****************************************************************************
 * Name: wct_server_thread
 ****************************************************************************/

static FAR void *wct_server_thread(FAR void *arg)
{
  FAR struct wct_server_s *server = arg;
  struct linger linger;
  int fd = -1;
  int i;

  for (i = 0; i < server->nanswers; i++)
    {
      FAR const struct wct_answer_s *answer = &server->answers[i];

      if (fd < 0)
        {
          fd = accept(server->listenfd, NULL, NULL);
          if (fd < 0 || server->stop)
            {
              break;
            }

          server->naccept++;
        }

      if (wct_server_request(server, fd))
        {
          wct_server_answer(server, fd, answer);
          if (answer->end == WCT_SAME_CONNECTION)
            {
              continue;
            }

          if (answer->end == WCT_KEEP_OPEN)
            {
              /* Wait until the library closes it */

              char byte;

              while (recv(fd, &byte, 1, 0) > 0)
                {
                }
            }
          else if (answer->end == -ECONNRESET)
            {
              linger.l_onoff  = 1;
              linger.l_linger = 0;
              if (setsockopt(fd, SOL_SOCKET, SO_LINGER, &linger,
                             sizeof(linger)) < 0)
                {
                  server->error = errno;
                }
            }
        }

      close(fd);
      fd = -1;
    }

  if (fd >= 0)
    {
      close(fd);
    }

  return NULL;
}

/****************************************************************************
 * Name: wct_server_begin
 ****************************************************************************/

static void wct_server_begin(FAR struct wct_server_s *server,
                             FAR const struct wct_answer_s *answers,
                             int nanswers, FAR const void *addr,
                             socklen_t addrlen)
{
  memset(server, 0, sizeof(*server));
  server->answers  = answers;
  server->nanswers = nanswers;
  server->addrlen  = addrlen;
  memcpy(&server->addr, addr, addrlen);

  server->listenfd = socket(server->addr.ss_family, SOCK_STREAM, 0);
  assert_true(server->listenfd >= 0);
  assert_int_equal(bind(server->listenfd,
                        (FAR struct sockaddr *)&server->addr, addrlen), 0);
  assert_int_equal(listen(server->listenfd, 4), 0);
  if (server->addr.ss_family == AF_INET)
    {
      assert_int_equal(getsockname(server->listenfd,
                                   (FAR struct sockaddr *)&server->addr,
                                   &server->addrlen), 0);
      server->port =
        ntohs(((FAR struct sockaddr_in *)&server->addr)->sin_port);
    }

  assert_int_equal(pthread_create(&server->thread, NULL, wct_server_thread,
                                  server), 0);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_server_start
 *
 * Description:
 *   Listen on a free port of 127.0.0.1 and give the answers, one for each
 *   connection.
 *
 ****************************************************************************/

void wct_server_start(FAR struct wct_server_s *server,
                      FAR const struct wct_answer_s *answers, int nanswers)
{
  struct sockaddr_in addr;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  wct_server_begin(server, answers, nanswers, &addr, sizeof(addr));
}

#ifdef CONFIG_WEBCLIENT_NET_LOCAL
/****************************************************************************
 * Name: wct_server_start_local
 *
 * Description:
 *   The same with a unix domain socket
 *
 ****************************************************************************/

void wct_server_start_local(FAR struct wct_server_s *server,
                            FAR const struct wct_answer_s *answers,
                            int nanswers, FAR const char *path)
{
  struct sockaddr_un addr;

  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_LOCAL;
  strlcpy(addr.sun_path, path, sizeof(addr.sun_path));
  wct_server_begin(server, answers, nanswers, &addr, sizeof(addr));
}
#endif

/****************************************************************************
 * Name: wct_server_stop
 *
 * Description:
 *   Wait for the end of the server.  Answers that were not asked for are
 *   forgotten; server->naccept tells how many connections there were.
 *
 ****************************************************************************/

void wct_server_stop(FAR struct wct_server_s *server)
{
  server->stop = true;
  wct_server_connect(server);
  assert_int_equal(pthread_join(server->thread, NULL), 0);
  close(server->listenfd);
  assert_int_equal(server->error, 0);
}

/****************************************************************************
 * Name: wct_wait
 *
 * Description:
 *   Wait as webclient_get_poll_info() says, but not longer than the timeout.
 *
 ****************************************************************************/

int wct_wait(FAR struct webclient_context *ctx, int timeout)
{
  struct webclient_poll_info info;
  struct pollfd pfd;

  memset(&info, 0xa5, sizeof(info));
  assert_int_equal(webclient_get_poll_info(ctx, &info), 0);
  assert_int_not_equal(info.flags, 0);
  memset(&pfd, 0, sizeof(pfd));
  pfd.fd = info.fd;
  pfd.events |= (info.flags & WEBCLIENT_POLL_INFO_WANT_READ) != 0 ?
                POLLIN : 0;
  pfd.events |= (info.flags & WEBCLIENT_POLL_INFO_WANT_WRITE) != 0 ?
                POLLOUT : 0;
  return poll(&pfd, 1, timeout);
}
