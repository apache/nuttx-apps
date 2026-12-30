/****************************************************************************
 * apps/testing/net/webclient/host/https.c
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

/* The web client with real sockets and with the TLS of OpenSSL.  https.py
 * starts the servers, and this program with these arguments:
 *
 *   URL      What to get
 *   PROXY    The URL of a proxy, or "-"
 *   MODE     "block" or "nonblock"
 *   CAFILE   The certificate to trust
 *   POST     The body of a POST request, can be missing
 *
 * It writes the result and the status to stderr, and the body to stdout.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>

#include "netutils/webclient.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TIMEOUT 20000          /* Milliseconds */

/* The functions of OpenSSL, with names as in the coding standard */

#define err_print_errors_fp           ERR_print_errors_fp
#define ssl_ctx_free                  SSL_CTX_free
#define ssl_ctx_load_verify_locations SSL_CTX_load_verify_locations
#define ssl_ctx_new                   SSL_CTX_new
#define ssl_ctx_set_verify            SSL_CTX_set_verify
#define ssl_connect                   SSL_connect
#define ssl_free                      SSL_free
#define ssl_get0_param                SSL_get0_param
#define ssl_get_error                 SSL_get_error
#define ssl_new                       SSL_new
#define ssl_read                      SSL_read
#define ssl_set_fd                    SSL_set_fd
#define ssl_set_tlsext_host_name      SSL_set_tlsext_host_name
#define ssl_shutdown                  SSL_shutdown
#define ssl_want_write                SSL_want_write
#define ssl_write                     SSL_write
#define tls_client_method             TLS_client_method
#define x509_verify_param_set1_host   X509_VERIFY_PARAM_set1_host

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct webclient_tls_connection
{
  SSL *ssl;
  int fd;
  FAR struct webclient_conn_s *lower; /* The one to the proxy, or NULL */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static SSL_CTX *g_ssl;
static bool g_nonblock;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: result_of
 *
 * Description:
 *   The result of an OpenSSL function as the library needs it
 *
 ****************************************************************************/

static int result_of(FAR struct webclient_tls_connection *conn, int ret)
{
  if (ret > 0)
    {
      return ret;
    }

  switch (ssl_get_error(conn->ssl, ret))
    {
      case SSL_ERROR_WANT_READ:
      case SSL_ERROR_WANT_WRITE:
        return -EAGAIN;

      case SSL_ERROR_ZERO_RETURN:
        return 0;

      default:
        err_print_errors_fp(stderr);
        return -EPROTO;
    }
}

/****************************************************************************
 * Name: handshake
 ****************************************************************************/

static int handshake(FAR struct webclient_tls_connection *conn)
{
  int ret = result_of(conn, ssl_connect(conn->ssl));

  return ret == 0 ? -EPROTO : ret > 0 ? 0 : ret;
}

/****************************************************************************
 * Name: tls_new
 ****************************************************************************/

static FAR struct webclient_tls_connection *tls_new(int fd,
                                                    FAR const char *hostname)
{
  FAR struct webclient_tls_connection *conn = calloc(1, sizeof(*conn));

  if (conn != NULL)
    {
      conn->fd  = fd;
      conn->ssl = ssl_new(g_ssl);
      ssl_set_tlsext_host_name(conn->ssl, hostname);
      x509_verify_param_set1_host(ssl_get0_param(conn->ssl), hostname, 0);
      ssl_set_fd(conn->ssl, fd);
    }

  return conn;
}

/****************************************************************************
 * Name: tls_close
 ****************************************************************************/

static int tls_close(FAR void *ctx,
                     FAR struct webclient_tls_connection *conn)
{
  ssl_shutdown(conn->ssl);
  ssl_free(conn->ssl);
  if (conn->lower != NULL)
    {
      webclient_conn_close(conn->lower);
      webclient_conn_free(conn->lower);
    }
  else
    {
      close(conn->fd);
    }

  free(conn);
  return 0;
}

/****************************************************************************
 * Name: open_socket
 ****************************************************************************/

static int open_socket(FAR const char *hostname, FAR const char *port)
{
  FAR struct addrinfo *info;
  struct addrinfo hint;
  int ret;
  int fd;

  memset(&hint, 0, sizeof(hint));
  hint.ai_family   = AF_INET;
  hint.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(hostname, port, &hint, &info) != 0)
    {
      return -EHOSTUNREACH;
    }

  fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0 || connect(fd, info->ai_addr, info->ai_addrlen) < 0)
    {
      ret = -errno;
      if (fd >= 0)
        {
          close(fd);
        }

      fd = ret;
    }

  freeaddrinfo(info);
  return fd;
}

/****************************************************************************
 * Name: tls_connect
 ****************************************************************************/

static int tls_connect(FAR void *ctx, FAR const char *hostname,
                       FAR const char *port, unsigned int timeout,
                       FAR struct webclient_tls_connection **connp)
{
  int ret;
  int fd;

  if (*connp == NULL)
    {
      fd = open_socket(hostname, port);
      if (fd < 0)
        {
          return fd;
        }

      if (g_nonblock)
        {
          fcntl(fd, F_SETFL, O_NONBLOCK);
        }

      *connp = tls_new(fd, hostname);
      if (*connp == NULL)
        {
          close(fd);
          return -ENOMEM;
        }
    }

  ret = handshake(*connp);
  if (ret != 0 && ret != -EAGAIN)
    {
      tls_close(ctx, *connp);
      *connp = NULL;
    }

  return ret;
}

/****************************************************************************
 * Name: tls_send and tls_recv
 ****************************************************************************/

static ssize_t tls_send(FAR void *ctx,
                        FAR struct webclient_tls_connection *conn,
                        FAR const void *buf, size_t len)
{
  return result_of(conn, ssl_write(conn->ssl, buf, len));
}

static ssize_t tls_recv(FAR void *ctx,
                        FAR struct webclient_tls_connection *conn,
                        FAR void *buf, size_t len)
{
  return result_of(conn, ssl_read(conn->ssl, buf, len));
}

/****************************************************************************
 * Name: tls_poll
 ****************************************************************************/

static int tls_poll(FAR void *ctx, FAR struct webclient_tls_connection *conn,
                    FAR struct webclient_poll_info *info)
{
  info->fd    = conn->fd;
  info->flags = ssl_want_write(conn->ssl) ? WEBCLIENT_POLL_INFO_WANT_WRITE :
                                            WEBCLIENT_POLL_INFO_WANT_READ;
  return 0;
}

/****************************************************************************
 * Name: wait_for
 ****************************************************************************/

static bool wait_for(int fd, unsigned int flags)
{
  struct pollfd pfd;

  pfd.fd     = fd;
  pfd.events = 0;
  if ((flags & WEBCLIENT_POLL_INFO_WANT_WRITE) != 0)
    {
      pfd.events |= POLLOUT;
    }

  if ((flags & WEBCLIENT_POLL_INFO_WANT_READ) != 0)
    {
      pfd.events |= POLLIN;
    }

  return poll(&pfd, 1, TIMEOUT) > 0;
}

/****************************************************************************
 * Name: tls_init
 *
 * Description:
 *   TLS in a tunnel through a proxy.  The library calls this only once, so
 *   it has to wait for the end of the handshake.
 *
 ****************************************************************************/

static int tls_init(FAR void *ctx, FAR struct webclient_conn_s *lower,
                    FAR const char *hostname, unsigned int timeout,
                    FAR struct webclient_tls_connection **connp)
{
  FAR struct webclient_tls_connection *conn;
  struct webclient_poll_info info;
  int ret;

  conn = tls_new(lower->sockfd, hostname);
  if (conn == NULL)
    {
      return -ENOMEM;
    }

  do
    {
      ret = handshake(conn);
      if (ret == -EAGAIN)
        {
          tls_poll(ctx, conn, &info);
          if (!wait_for(info.fd, info.flags))
            {
              ret = -ETIMEDOUT;
            }
        }
    }
  while (ret == -EAGAIN);

  if (ret != 0)
    {
      ssl_free(conn->ssl);
      free(conn);
      return ret;
    }

  conn->lower = lower;
  *connp      = conn;
  return 0;
}

/****************************************************************************
 * Name: sink
 ****************************************************************************/

static int sink(FAR char **buffer, int offset, int datend, FAR int *buflen,
                FAR void *arg)
{
  size_t len = datend - offset;

  return fwrite(*buffer + offset, 1, len, stdout) == len ? 0 : -EIO;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static const struct webclient_tls_ops ops =
  {
    .connect         = tls_connect,
    .send            = tls_send,
    .recv            = tls_recv,
    .close           = tls_close,
    .get_poll_info   = tls_poll,
    .init_connection = tls_init,
  };

  static char buffer[1024];
  struct webclient_poll_info info;
  struct webclient_context ctx;
  int ret;

  if (argc < 5)
    {
      return 2;
    }

  g_nonblock = strcmp(argv[3], "nonblock") == 0;
  g_ssl      = ssl_ctx_new(tls_client_method());
  if (g_ssl == NULL ||
      ssl_ctx_load_verify_locations(g_ssl, argv[4], NULL) != 1)
    {
      err_print_errors_fp(stderr);
      return 2;
    }

  ssl_ctx_set_verify(g_ssl, SSL_VERIFY_PEER, NULL);

  webclient_set_defaults(&ctx);
  ctx.protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
  ctx.url              = argv[1];
  ctx.proxy            = strcmp(argv[2], "-") == 0 ? NULL : argv[2];
  ctx.buffer           = buffer;
  ctx.buflen           = sizeof(buffer);
  ctx.sink_callback    = sink;
  ctx.tls_ops          = &ops;
  ctx.timeout_sec      = TIMEOUT / 1000;
  if (g_nonblock)
    {
      ctx.flags |= WEBCLIENT_FLAG_NON_BLOCKING;
    }

  if (argc > 5)
    {
      ctx.method = "POST";
      webclient_set_static_body(&ctx, argv[5], strlen(argv[5]));
    }

  while ((ret = webclient_perform(&ctx)) == -EAGAIN && g_nonblock)
    {
      if (webclient_get_poll_info(&ctx, &info) != 0 ||
          !wait_for(info.fd, info.flags))
        {
          webclient_abort(&ctx);
          ret = -ETIMEDOUT;
          break;
        }
    }

  ssl_ctx_free(g_ssl);
  fflush(stdout);
  fprintf(stderr, "result %d, status %u\n", ret, ctx.http_status);
  return ret == 0 ? 0 : 1;
}
