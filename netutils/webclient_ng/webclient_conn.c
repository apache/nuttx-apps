/****************************************************************************
 * apps/netutils/webclient_ng/webclient_conn.c
 *
 * SPDX-License-Identifier: BSD-3-Clause
 * SPDX-FileCopyrightText: 2014, 2020 Gregory Nutt. All rights reserved.
 * SPDX-FileCopyrightText: 2011-2012 Gregory Nutt. All rights reserved.
 * SPDX-FileCopyrightText: 2007, 2009 Gregory Nutt. All rights reserved.
 * SPDX-FileCopyrightText: 2002 Adam Dunkels. All rights reserved.
 * SPDX-FileContributor: Gregory Nutt <gnutt@nuttx.org>
 * SPDX-FileContributor: Adam Dunkels <adam@dunkels.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer in the documentation and/or other materials provided
 *    with the distribution.
 * 3. The name of the author may not be used to endorse or promote
 *    products derived from this software without specific prior
 *    written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS
 * OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
 * GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>
#include <nuttx/debug.h>

#include <sys/socket.h>
#include <sys/time.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(CONFIG_WEBCLIENT_NET_LOCAL)
#  include <sys/un.h>
#endif

#include "webclient_internal.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

union address_u
{
  struct sockaddr sa;
  struct sockaddr_in in;
#if defined(CONFIG_WEBCLIENT_NET_LOCAL)
  struct sockaddr_un un;
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: get_host_ip
 *
 * Description:
 *   Call getaddrinfo() to get the IPv4 address associated with a hostname.
 *
 * Input Parameters
 *   hostname - The host name to use in the nslookup.
 *
 * Output Parameters
 *   dest     - The location to return the IPv4 address.
 *
 * Returned Value:
 *   Zero (OK) on success; ERROR on failure.
 *
 ****************************************************************************/

static int get_host_ip(FAR char *hostname, FAR struct in_addr *dest)
{
#ifdef CONFIG_LIBC_NETDB
  FAR struct addrinfo hint;
  FAR struct addrinfo *info;
  FAR struct sockaddr_in *addr;

  memset(&hint, 0, sizeof(hint));
  hint.ai_family = AF_INET;

  if (getaddrinfo(hostname, NULL, &hint, &info) != OK)
    {
      return ERROR;
    }

  addr = (FAR struct sockaddr_in *)info->ai_addr;
  memcpy(dest, &addr->sin_addr, sizeof(struct in_addr));

  freeaddrinfo(info);
  return OK;
#else
  /* No host name support */

  /* Convert strings to numeric IPv4 address */

  int ret = inet_pton(AF_INET, hostname, dest);

  /* The inet_pton() function returns 1 if the conversion succeeds. It will
   * return 0 if the input is not a valid IPv4 dotted-decimal string or -1
   * with errno set to EAFNOSUPPORT if the address family argument is
   * unsupported.
   */

  return (ret > 0) ? OK : ERROR;
#endif
}

/****************************************************************************
 * Name: get_address
 *
 * Description:
 *   Where to connect to: the server, the proxy, or the local socket of the
 *   application
 *
 ****************************************************************************/

static int get_address(FAR const struct webclient_context *ctx,
                       FAR struct wget_s *ws, FAR union address_u *addr,
                       FAR socklen_t *len)
{
  FAR struct wget_server_s *server = &ws->server[ctx->proxy != NULL];

  memset(addr, 0, sizeof(*addr));
#if defined(CONFIG_WEBCLIENT_NET_LOCAL)
  if (ctx->unix_socket_path != NULL)
    {
      addr->un.sun_family = AF_LOCAL;
      if (strlcpy(addr->un.sun_path, ctx->unix_socket_path,
                  sizeof(addr->un.sun_path)) >= sizeof(addr->un.sun_path))
        {
          nerr("ERROR: unix_socket_path is too long\n");
          return -E2BIG;
        }

#if !defined(__NuttX__) && !defined(__linux__)
      addr->un.sun_len = SUN_LEN(&addr->un);
#endif
      *len = sizeof(addr->un);
      return 0;
    }
#endif

  /* Get the server address from the host name */

  addr->in.sin_family = AF_INET;
  addr->in.sin_port   = htons(server->port);
  if (get_host_ip(server->hostname, &addr->in.sin_addr) < 0)
    {
      /* Could not resolve host (or malformed IP address) */

      nwarn("WARNING: Failed to resolve hostname\n");
      return -EHOSTUNREACH;
    }

  *len = sizeof(addr->in);
  return 0;
}

/****************************************************************************
 * Name: now
 *
 * Description:
 *   The time in milliseconds, from any beginning.  Only a difference has a
 *   meaning, and it is correct for 49 days.
 *
 ****************************************************************************/

static uint32_t now(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint32_t)ts.tv_sec * 1000 + (uint32_t)ts.tv_nsec / 1000000;
}

/****************************************************************************
 * Name: to_timeout
 *
 * Description:
 *   Convert a timeout to milliseconds.  More than 24 days have no place in
 *   the result, so this is as no timeout.
 *
 ****************************************************************************/

static int to_timeout(uintmax_t sec, long usec)
{
  return sec >= INT_MAX / 1000 ? 0 :
         (int)sec * 1000 + (int)((usec + 999) / 1000);
}

/****************************************************************************
 * Name: wait_socket
 *
 * Description:
 *   Wait for an event of a socket.  Signals do not make this longer.
 *
 * Input Parameters:
 *   sockfd  - The socket
 *   events  - POLLIN or POLLOUT
 *   start   - When the operation began, from now()
 *   timeout - How long it can take, in milliseconds.  A negative value is
 *             for no limit.
 *
 * Returned Value:
 *   1 if the socket is ready or has an error, 0 at the end of the time, or a
 *   negated errno value.
 *
 ****************************************************************************/

static int wait_socket(int sockfd, short events, uint32_t start, int timeout)
{
  struct pollfd pfd;
  uint32_t passed;
  int left;
  int ret;

  pfd.fd     = sockfd;
  pfd.events = events;
  do
    {
      left = timeout;
      if (timeout > 0)
        {
          passed = now() - start;
          left   = passed < (uint32_t)timeout ? timeout - (int)passed : 0;
        }

      ret = poll(&pfd, 1, left);
    }
  while (ret < 0 && errno == EINTR);

  return ret < 0 ? -errno : ret;
}

/****************************************************************************
 * Name: wait_again
 *
 * Description:
 *   A signal has interrupted send() or recv().  Wait until it can go on, but
 *   not longer than the timeout of the socket.  This happens seldom, so
 *   transfer() does not have the stack for it.
 *
 * Input Parameters:
 *   sockfd - The socket
 *   events - POLLIN or POLLOUT
 *   start  - When the operation began, from now()
 *
 * Returned Value:
 *   1 to try it again, -EAGAIN at the end of the timeout as send() and
 *   recv(), or another negated errno value.
 *
 ****************************************************************************/

static noinline_function int wait_again(int sockfd, short events,
                                        uint32_t start)
{
  struct timeval tv;
  socklen_t len = sizeof(tv);
  int ret;

  if (getsockopt(sockfd, SOL_SOCKET,
                 events == POLLIN ? SO_RCVTIMEO : SO_SNDTIMEO,
                 &tv, &len) < 0)
    {
      return -errno;
    }

  ret = to_timeout(tv.tv_sec, tv.tv_usec);
  if (ret == 0)
    {
      /* There is no timeout, or the socket does not block */

      return 1;
    }

  ret = wait_socket(sockfd, events, start, ret);
  return ret == 0 ? -EAGAIN : ret;
}

/****************************************************************************
 * Name: transfer
 *
 * Description:
 *   Do send() for POLLOUT, or recv() for POLLIN, also if signals come.
 *
 * Returned Value:
 *   As send() and recv(), but with a negated errno value.  After -EAGAIN
 *   webclient_get_poll_info() tells what to wait for.
 *
 ****************************************************************************/

static ssize_t transfer(FAR struct webclient_conn_s *conn, FAR void *buffer,
                        size_t len, short events)
{
  uint32_t start = now();
  ssize_t ret;

  do
    {
      /* If the server has closed the connection, the result says it.  There
       * is no need for a signal.
       */

      ret = events == POLLIN ?
            recv(conn->sockfd, buffer, len, 0) :
            send(conn->sockfd, buffer, len, MSG_NOSIGNAL);
      if (ret >= 0)
        {
          return ret;
        }

      ret = -errno;
      if (ret == -EINTR)
        {
          ret = wait_again(conn->sockfd, events, start);
        }
    }
  while (ret > 0);

  if (ret == -EAGAIN)
    {
      conn->flags |= events == POLLIN ? CONN_WANT_READ : CONN_WANT_WRITE;
    }

  return ret;
}

/****************************************************************************
 * Name: end_connect
 *
 * Description:
 *   Wait for the end of a connection that connect() has only begun.
 *
 * Input Parameters:
 *   sockfd  - The socket
 *   start   - When it began, from now()
 *   timeout - As for wait_socket(), so 0 is not to wait
 *
 * Returned Value:
 *   Zero (OK) when the socket is connected, -EINPROGRESS at the end of the
 *   time, or another negated errno value.
 *
 ****************************************************************************/

static int end_connect(int sockfd, uint32_t start, int timeout)
{
  socklen_t len = sizeof(int);
  int err;
  int ret = wait_socket(sockfd, POLLOUT, start, timeout);

  if (ret == 0)
    {
      return -EINPROGRESS;
    }

  if (ret > 0)
    {
      ret = getsockopt(sockfd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 ?
            -errno : -err;
    }

  return ret;
}

/****************************************************************************
 * Name: connect_tls
 *
 * Description:
 *   Connect to the server with TLS.  If the call has to be repeated, the
 *   connection can already be there.
 *
 ****************************************************************************/

static int connect_tls(FAR const struct webclient_context *ctx,
                       FAR struct wget_s *ws)
{
  char port_str[sizeof("65535")];
  int ret;

  snprintf(port_str, sizeof(port_str), "%u", ws->server->port);
  ret = ctx->tls_ops->connect(ctx->tls_ctx, ws->server->hostname, port_str,
                              ctx->timeout_sec, &ws->conn->tls_conn);
  if (ret != 0 && !wget_waits(ctx, ret))
    {
      ws->conn->tls_conn = NULL;
    }

  ws->need_conn_close = ret == 0 || ws->conn->tls_conn != NULL;
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webclient_open_socket
 *
 * Description:
 *   Create the socket for a connection without TLS.
 *
 ****************************************************************************/

int webclient_open_socket(FAR const struct webclient_context *ctx,
                          FAR struct wget_s *ws)
{
  FAR struct webclient_conn_s *conn = ws->conn;
  struct timeval tv;
  int domain = PF_INET;
  int flags;
  int ret;

#if defined(CONFIG_WEBCLIENT_NET_LOCAL)
  if (ctx->unix_socket_path != NULL)
    {
      domain = PF_LOCAL;
    }
#endif

  conn->sockfd = socket(domain, SOCK_STREAM, 0);
  if (conn->sockfd < 0)
    {
      ret = -errno;
      nerr("ERROR: socket failed: %d\n", -ret);
      return ret;
    }

  ws->need_conn_close = true;
  ws->connecting      = false;
  if (WGET_NONBLOCKING(ctx))
    {
      flags = fcntl(conn->sockfd, F_GETFL, 0);
      if (flags < 0 ||
          fcntl(conn->sockfd, F_SETFL, flags | O_NONBLOCK) < 0)
        {
          ret = -errno;
          nerr("ERROR: F_SETFL failed: %d\n", ret);
          return ret;
        }

      return 0;
    }

  /* Set send and receive timeout values */

  tv.tv_sec  = ctx->timeout_sec;
  tv.tv_usec = 0;
  if (setsockopt(conn->sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv,
                 sizeof(tv)) != 0 ||
      setsockopt(conn->sockfd, SOL_SOCKET, SO_SNDTIMEO, &tv,
                 sizeof(tv)) != 0)
    {
      ret = -errno;
      nerr("ERROR: setsockopt failed: %d\n", ret);
      return ret;
    }

  return 0;
}

/****************************************************************************
 * Name: webclient_connect
 *
 * Description:
 *   Connect to the server or to the proxy.  Without blocking this returns
 *   -EINPROGRESS until the connection is there, and the next call goes on
 *   with the same one.
 *
 ****************************************************************************/

int webclient_connect(FAR const struct webclient_context *ctx,
                      FAR struct wget_s *ws)
{
  int sockfd = ws->conn->sockfd;
  union address_u addr;
  uint32_t start;
  socklen_t len;
  int ret;

  if (WGET_TLS(ws->conn))
    {
      return connect_tls(ctx, ws);
    }

  if (WGET_NONBLOCKING(ctx) && ws->connecting)
    {
      return end_connect(sockfd, 0, 0);
    }

  ret = get_address(ctx, ws, &addr, &len);
  if (ret < 0)
    {
      return ret;
    }

  /* The system will assign me an arbitrary local port that is not in use */

  start = now();
  if (connect(sockfd, &addr.sa, len) == 0)
    {
      return 0;
    }

  ret = -errno;
  DEBUGASSERT(ret < 0);
  if (ret != -EINPROGRESS && ret != -EINTR)
    {
      return ret;
    }

  /* The connection goes on, also after a signal (POSIX) */

  if (WGET_NONBLOCKING(ctx))
    {
      ws->connecting = true;
      return -EINPROGRESS;
    }

  ret = to_timeout(ctx->timeout_sec, 0);
  ret = end_connect(sockfd, start, ret == 0 ? -1 : ret);
  return ret == -EINPROGRESS ? -ETIMEDOUT : ret;
}

#ifdef WGET_HAVE_TLS_TUNNEL
/****************************************************************************
 * Name: webclient_connect_tunnel
 *
 * Description:
 *   Begin TLS in the tunnel through the proxy.  After that the connection
 *   belongs to the TLS implementation, and the request gets a new one.
 *
 ****************************************************************************/

int webclient_connect_tunnel(FAR const struct webclient_context *ctx,
                             FAR struct wget_s *ws)
{
  FAR struct webclient_conn_s *conn;
  int ret;

  conn = calloc(1, sizeof(struct webclient_conn_s));
  if (conn == NULL)
    {
      return -ENOMEM;
    }

  /* Revisit: the connection should have timeout configured already.
   * Configuring it again here is redundant.
   */

  ret = ctx->tls_ops->init_connection(ctx->tls_ctx, ws->conn,
                                      ws->server->hostname,
                                      ctx->timeout_sec, &conn->tls_conn);
  if (ret == 0)
    {
      conn->tls     = true;
      conn->tls_ops = ctx->tls_ops;
      conn->tls_ctx = ctx->tls_ctx;
      ws->conn      = conn;
      return 0;
    }

  free(conn);

  /* Note: restarting tls_ops->init_connection is not implemented, so this is
   * the end of the request.
   */

  if (ret == -EAGAIN || ret == -EINPROGRESS || ret == -EALREADY)
    {
      return -ENOTSUP;
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: webclient_conn_send
 ****************************************************************************/

ssize_t webclient_conn_send(FAR struct webclient_conn_s *conn,
                            FAR const void *buffer, size_t len)
{
  if (WGET_TLS(conn))
    {
      return conn->tls_ops->send(conn->tls_ctx, conn->tls_conn, buffer,
                                 len);
    }

  return transfer(conn, (FAR void *)buffer, len, POLLOUT);
}

/****************************************************************************
 * Name: webclient_conn_recv
 ****************************************************************************/

ssize_t webclient_conn_recv(FAR struct webclient_conn_s *conn,
                            FAR void *buffer, size_t len)
{
  if (WGET_TLS(conn))
    {
      return conn->tls_ops->recv(conn->tls_ctx, conn->tls_conn, buffer,
                                 len);
    }

  return transfer(conn, buffer, len, POLLIN);
}

/****************************************************************************
 * Name: webclient_conn_close
 ****************************************************************************/

void webclient_conn_close(FAR struct webclient_conn_s *conn)
{
  if (WGET_TLS(conn))
    {
      conn->tls_ops->close(conn->tls_ctx, conn->tls_conn);

      /* After a redirection 'connect' begins a new connection */

      conn->tls_conn = NULL;
    }
  else
    {
      close(conn->sockfd);
    }
}

/****************************************************************************
 * Name: webclient_conn_free
 ****************************************************************************/

void webclient_conn_free(FAR struct webclient_conn_s *conn)
{
  DEBUGASSERT(conn != NULL);
  free(conn);
}
