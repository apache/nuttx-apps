/****************************************************************************
 * apps/netutils/webclient_ng/webclient.c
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

/* An HTTP/1.x client with the interface of netutils/webclient.h.
 *
 * webclient_perform() is a state machine: each state is a function in this
 * file.  They use the parser of the answer, the functions for URLs, for the
 * request and for the connection in the other files.
 *
 * The state of a request is one block of memory.  What the application has
 * anyway is not copied: the headers and all other data of the context have
 * to stay until the request is complete, or aborted.  Only the URL can also
 * be in the buffer, and without blocking it is copied by the first call.
 *
 * What an application can rely on:
 *
 * - The end of the body ends the request (RFC 9112 6.3), also if the server
 *   leaves the connection open.  HEAD, 1xx, 204 and 304 are supported.
 * - An answer with an unclear length is an error.
 * - A redirection is followed up to CONFIG_WEBCLIENT_MAXREDIRECT times.
 *   The next one ends the request with ELOOP, and http_status is set.
 *   After 303 the request becomes GET without a body and without the headers
 *   for it, the others repeat it.  If there is more than one Location, the
 *   first one counts.  A 300 without Location is a normal answer.
 *   If they lead to another server, the Authorization, Cookie and
 *   Proxy-Authorization headers of the application are not sent.
 *   With WEBCLIENT_FLAG_ALL_HEADERS, header_callback decides what the next
 *   request is.  If it changes nothing, a 303 repeats the request too.
 * - https through a proxy: proxy_headers are only for the proxy, headers are
 *   only for the server.
 * - The buffer can be changed in the sink callback if the request is
 *   HTTP/1.0 and the answer has no chunks.
 * - timeout_sec is for each operation that waits: connect, send, receive.
 *   Signals do not make it longer.
 * - If body_callback gives no data before the end of the body, the request
 *   fails with EIO.
 * - Without blocking, a callback can return -EAGAIN if it needs more time.
 *   Then webclient_perform() returns -EAGAIN, and the next call gives the
 *   same data to the callback again.  The flags of webclient_get_poll_info()
 *   are 0 in this case: there is nothing to wait for at the connection.
 *
 * What the connect method of an implementation of TLS can rely on:
 *
 * - *connp is NULL when a connection begins.
 * - If the method returns -EAGAIN, -EINPROGRESS or -EALREADY without
 *   blocking, *connp stays as the method has set it.  If it is not NULL
 *   then, webclient_abort() calls the close method.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>
#include <nuttx/debug.h>

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "netutils/webclient.h"

#include "webclient_internal.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifndef CONFIG_WEBCLIENT_TIMEOUT
#  define CONFIG_WEBCLIENT_TIMEOUT 10
#endif

#ifdef CONFIG_DEBUG_ASSERTIONS
#define _CHECK_STATE(ctx, s) DEBUGASSERT((ctx)->state == (s))
#define _SET_STATE(ctx, s)   ctx->state = (s)
#else
#define _CHECK_STATE(ctx, s) do {} while (0)
#define _SET_STATE(ctx, s)   do {} while (0)
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: free_ws
 *
 * Description:
 *   Close the connection and free the state of a request.
 *
 ****************************************************************************/

static void free_ws(FAR struct webclient_context *ctx)
{
  FAR struct wget_s *ws = ctx->ws;

  if (ws == NULL)
    {
      return;
    }

  if (ws->conn != NULL)
    {
      if (ws->need_conn_close)
        {
          webclient_conn_close(ws->conn);
        }

      webclient_conn_free(ws->conn);
    }

  free(ws->filename);
  free(ws);
  ctx->ws = NULL;
}

#ifdef CONFIG_WEBCLIENT_UPLOAD
/****************************************************************************
 * Name: webclient_static_body_func
 ****************************************************************************/

static int webclient_static_body_func(FAR void *buffer,
                                      FAR size_t *sizep,
                                      FAR const void * FAR *datap,
                                      size_t reqsize,
                                      FAR void *ctx)
{
  UNUSED(buffer);
  *datap = ctx;
  *sizep = reqsize;
  return 0;
}
#endif

/****************************************************************************
 * Name: is_redirection
 *
 * Description:
 *   The Location header of these answers has the next URL.  304 (not
 *   modified) and 305 (use proxy) are no redirections.
 *
 ****************************************************************************/

static bool is_redirection(unsigned int http_status)
{
  return http_status / 100 == 3 && http_status != 304 && http_status != 305;
}

/****************************************************************************
 * Name: wget_follows
 *
 * Description:
 *   Does the request go on with another URL after this answer?  Not if the
 *   application does not want it.  And there is none after CONNECT: the
 *   application or the request with the tunnel get the status.
 *
 ****************************************************************************/

static bool wget_follows(FAR const struct webclient_context *ctx)
{
  return (ctx->flags &
          (WEBCLIENT_FLAG_TUNNEL | WEBCLIENT_FLAG_NO_REDIRECT)) == 0 &&
         is_redirection(ctx->http_status);
}

/****************************************************************************
 * Name: wget_all_headers
 *
 * Description:
 *   Does the application get the complete header?  Then it also decides what
 *   the request after a redirection is.
 *
 ****************************************************************************/

static bool wget_all_headers(FAR const struct webclient_context *ctx)
{
  return (ctx->flags & WEBCLIENT_FLAG_ALL_HEADERS) != 0 &&
         ctx->header_callback != NULL;
}

/****************************************************************************
 * Name: wget_call_header
 *
 * Description:
 *   Give a line of the header to the application.  Only a negative result is
 *   an error.
 *
 ****************************************************************************/

static int wget_call_header(FAR struct webclient_context *ctx,
                            FAR const char *line, bool truncated)
{
  int ret = ctx->header_callback(line, truncated, ctx->header_callback_arg);

  return ret < 0 ? ret : 0;
}

/****************************************************************************
 * Name: wget_status
 *
 * Description:
 *   The status line of the final answer
 *
 ****************************************************************************/

static int wget_status(FAR struct webclient_context *ctx,
                       FAR struct wget_s *ws)
{
  ninfo("Got HTTP status %u\n", ws->event.status);
  ctx->http_status = ws->event.status;
  if (ctx->http_reason != NULL)
    {
      strlcpy(ctx->http_reason, ws->event.value, ctx->http_reason_len);
    }

  return wget_all_headers(ctx) ?
         wget_call_header(ctx, ws->event.data, false) : 0;
}

/****************************************************************************
 * Name: wget_own_path
 *
 * Description:
 *   Until now the path is a part of the URL of the application.  Copy it to
 *   'filename', where it can change and does not depend on the application.
 *
 ****************************************************************************/

static int wget_own_path(FAR struct wget_s *ws)
{
  int ret;

  if (ws->filename != NULL)
    {
      return 0;
    }

  ws->filename = malloc(CONFIG_WEBCLIENT_MAXFILENAME);
  if (ws->filename == NULL)
    {
      return -ENOMEM;
    }

  ws->filename[0] = '/';
  ret = webclient_copy_path(ws->filename + 1,
                            CONFIG_WEBCLIENT_MAXFILENAME - 1, ws->path);
  ws->path = ws->filename + 1;
  return ret;
}

#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
/****************************************************************************
 * Name: wget_location
 *
 * Description:
 *   A header line of a redirection.  If this is Location, change to the new
 *   server and path.
 *
 ****************************************************************************/

static int wget_location(FAR struct wget_s *ws)
{
  FAR struct webclient_event_s *ev = &ws->event;
  int ret;

  /* If there are more of them, the first one counts */

  if (ws->got_location || !webclient_header_is(ev->data, "Location"))
    {
      return 0;
    }

  if (ev->truncated)
    {
      nerr("ERROR: truncated a header due to "
           "small CONFIG_WEBCLIENT_MAXHTTPLINE\n");
      return -E2BIG;
    }

  ret = wget_own_path(ws);
  if (ret < 0)
    {
      return ret;
    }

  /* The callback had the complete line, so it can be changed now */

  ev->value[ev->valuelen] = '\0';
  ninfo("Redirect to location: '%s'\n", ev->value);
  ret = webclient_follow_location(ev->value, ws->server, ws->filename,
                                  &ws->other_server);
  ws->got_location = ret == 0;
  return ret;
}

#else
/****************************************************************************
 * Name: wget_location
 *
 * Description:
 *   A header line of a redirection.  Without redirections it only matters if
 *   this is Location.
 *
 ****************************************************************************/

static int wget_location(FAR struct wget_s *ws)
{
  ws->got_location |= webclient_header_is(ws->event.data, "Location");
  return 0;
}
#endif

/****************************************************************************
 * Name: wget_redirect
 *
 * Description:
 *   The header of a redirection is complete.
 *
 ****************************************************************************/

static int wget_redirect(FAR struct webclient_context *ctx,
                         FAR struct wget_s *ws)
{
  if (ws->got_location)
    {
      ws->state = WEBCLIENT_STATE_REDIRECT;
      return 0;
    }

  /* The body of a 300 can have a list for the user (RFC 9110 15.4.1) */

  if (ctx->http_status == 300)
    {
      return 0;
    }

  nerr("ERROR: Redirect w/o Location header\n");
  return -EPROTO;
}

/****************************************************************************
 * Name: wget_header
 *
 * Description:
 *   A header line.  The parser has already used the ones for the length of
 *   the body.
 *
 ****************************************************************************/

static int wget_header(FAR struct webclient_context *ctx,
                       FAR struct wget_s *ws)
{
  FAR struct webclient_event_s *ev = &ws->event;
  int ret;

  ninfo("Got HTTP header line%s: %s\n",
        ev->truncated ? " (truncated)" : "", ev->data);

  if (ctx->header_callback)
    {
      ret = wget_call_header(ctx, ev->data, ev->truncated);
      if (ret < 0)
        {
          return ret;
        }
    }

  /* Location is not only for redirections (RFC 9110 10.2.2) */

  return wget_follows(ctx) ? wget_location(ws) : 0;
}

/****************************************************************************
 * Name: wget_headers_end
 *
 * Description:
 *   After the header it is clear if there is a tunnel or a redirection.
 *   Nobody needs the body of a redirection.
 *
 ****************************************************************************/

static int wget_headers_end(FAR struct webclient_context *ctx,
                            FAR struct wget_s *ws)
{
  int ret;

  if (wget_all_headers(ctx))
    {
      ret = wget_call_header(ctx, "", false);
      if (ret < 0)
        {
          return ret;
        }
    }

  if ((ctx->flags & WEBCLIENT_FLAG_TUNNEL) != 0)
    {
      if (ctx->http_status / 100 == 2)
        {
          ninfo("Tunnel established\n");
          ws->state = WEBCLIENT_STATE_TUNNEL_ESTABLISHED;
          return 0;
        }

      ninfo("HTTP error from tunnelling proxy: %u\n", ctx->http_status);
    }

  return wget_follows(ctx) ? wget_redirect(ctx, ws) : 0;
}

/****************************************************************************
 * Name: wget_body
 *
 * Description:
 *   Let the client decide what to do with a part of the body.  It is
 *   somewhere in the buffer.
 *
 ****************************************************************************/

static int wget_body(FAR struct webclient_context *ctx,
                     FAR struct wget_s *ws)
{
  FAR struct webclient_event_s *ev = &ws->event;
  FAR char *orig_buffer = ws->buffer;
  int orig_buflen = ws->buflen;
  int offset = ev->data - ws->buffer;
  int ret = 0;

  ninfo("Processing %zu bytes of the resp body\n", ev->len);
  if (ctx->sink_callback)
    {
      ret = ctx->sink_callback(&ws->buffer, offset, offset + ev->len,
                               &ws->buflen, ctx->sink_callback_arg);
      if (ret != 0 && ret != -EAGAIN)
        {
          return ret;
        }
    }
  else if (ctx->callback)
    {
      ctx->callback(&ws->buffer, offset, offset + ev->len, &ws->buflen,
                    ctx->sink_callback_arg);
    }

  if (orig_buffer != ws->buffer || orig_buflen != ws->buflen)
    {
      /* The buffer swapping API doesn't work for HTTP 1.1 chunked transfer
       * because the buffer here might already contain the next chunk header.
       * A server can also send chunks to HTTP 1.0.  And data that was
       * refused with -EAGAIN must stay where it is.  Without a buffer the
       * request cannot go on.
       */

      if (ctx->protocol_version == WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1 ||
          ev->chunked || ret != 0 || ws->buffer == NULL || ws->buflen <= 0)
        {
          return -EINVAL;
        }

      /* What is left in the old buffer does not belong to the body */

      ws->offset = 0;
      ws->datend = 0;
    }

  return ret;
}

#ifdef WGET_HAVE_TLS_TUNNEL
/****************************************************************************
 * Name: wget_proxy_event
 *
 * Description:
 *   Handle what the parser found in the answer of the proxy to CONNECT.  The
 *   application does not see it.
 *
 ****************************************************************************/

static int wget_proxy_event(FAR struct wget_s *ws)
{
  if (ws->event.type == WEBCLIENT_EVENT_STATUS)
    {
      if (ws->event.status / 100 != 2)
        {
          nerr("HTTP-level error %u on tunnel attempt\n", ws->event.status);

          /* 407 Proxy Authentication Required */

          return ws->event.status == 407 ? -EPERM : -EIO;
        }
    }
  else if (ws->event.type == WEBCLIENT_EVENT_HEADERS_END)
    {
      ws->state = WEBCLIENT_STATE_TUNNEL;
    }

  return 0;
}
#endif

/****************************************************************************
 * Name: wget_event
 *
 * Description:
 *   Handle what the parser found.
 *
 ****************************************************************************/

static int wget_event(FAR struct webclient_context *ctx,
                      FAR struct wget_s *ws)
{
#ifdef WGET_HAVE_TLS_TUNNEL
  if (ws->connect_proxy)
    {
      return wget_proxy_event(ws);
    }
#endif

  switch (ws->event.type)
    {
      case WEBCLIENT_EVENT_STATUS:
        return wget_status(ctx, ws);

      case WEBCLIENT_EVENT_HEADER:
        return wget_header(ctx, ws);

      case WEBCLIENT_EVENT_HEADERS_END:
        return wget_headers_end(ctx, ws);

      case WEBCLIENT_EVENT_BODY:
        return wget_body(ctx, ws);

      default: /* WEBCLIENT_EVENT_END */
        ws->state = WEBCLIENT_STATE_DONE;
        return 0;
    }
}

/****************************************************************************
 * Name: wget_recv
 *
 * Description:
 *   Fill the empty buffer with data from the server.
 *
 ****************************************************************************/

static int wget_recv(FAR struct webclient_context *ctx,
                     FAR struct wget_s *ws)
{
  size_t want = ws->buflen;
  ssize_t ssz;
  int ret;

  ninfo("Reading new data\n");
  if (WGET_CONNECT_PROXY(ws) || (ctx->flags & WEBCLIENT_FLAG_TUNNEL) != 0)
    {
      /* When tunnelling, we want to avoid troubles with reading the starting
       * payload of the tunnelled protocol here, in case it's a
       * server-speaks-first protocol.
       */

      want = 1;
    }

  ssz = webclient_conn_recv(ws->conn, ws->buffer, want);
  if (ssz < 0)
    {
      nerr("ERROR: recv failed: %zd\n", -ssz);
      return ssz;
    }

  if (ssz == 0)
    {
      ret = webclient_parser_eof(&ws->parser);
      if (ret < 0)
        {
          nerr("Connection lost unexpectedly\n");
          return ret;
        }

      ninfo("Connection lost\n");
      ws->state = WEBCLIENT_STATE_DONE;
    }

  ninfo("Got %zd bytes data\n", ssz);
  ws->offset = 0;
  ws->datend = ssz;
  return 0;
}

/****************************************************************************
 * Name: wget_check_body
 *
 * Description:
 *   Is a request with this body possible?  The application can also change
 *   the body for the request after a redirection.
 *
 ****************************************************************************/

static int wget_check_body(FAR const struct webclient_context *ctx)
{
#ifndef CONFIG_WEBCLIENT_UPLOAD
  if (ctx->bodylen > 0)
    {
      nerr("ERROR: CONFIG_WEBCLIENT_UPLOAD is not set\n");
      return -ENOTSUP;
    }
#endif

  return 0;
}

/****************************************************************************
 * Name: wget_init
 *
 * Description:
 *   Allocate the state of a request, and parse the URLs.
 *
 ****************************************************************************/

static int wget_init(FAR struct webclient_context *ctx)
{
  FAR struct wget_s *ws;
  size_t size;
  int nservers = ctx->proxy != NULL ? 2 : 1;
  bool other;
  int ret;

#if defined(CONFIG_WEBCLIENT_NET_LOCAL)
  if (ctx->unix_socket_path != NULL && ctx->proxy != NULL)
    {
      nerr("ERROR: proxy with AF_LOCAL is not implemented");
      return -ENOTSUP;
    }
#endif

#ifndef CONFIG_WEBCLIENT_PROXY
  if (ctx->proxy != NULL)
    {
      nerr("ERROR: CONFIG_WEBCLIENT_PROXY is not set\n");
      return -ENOTSUP;
    }
#endif

#ifndef CONFIG_WEBCLIENT_NONBLOCKING
  if ((ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0)
    {
      nerr("ERROR: CONFIG_WEBCLIENT_NONBLOCKING is not set\n");
      return -ENOTSUP;
    }
#endif

  ret = wget_check_body(ctx);
  if (ret < 0)
    {
      return ret;
    }

  ws = calloc(1, sizeof(struct wget_s) +
                 nservers * sizeof(struct wget_server_s));
  if (ws == NULL)
    {
      return -ENOMEM;
    }

  ctx->ws = ws;
  ws->conn = calloc(1, sizeof(struct webclient_conn_s));
  if (ws->conn == NULL)
    {
      return -ENOMEM;
    }

  ws->buffer = ctx->buffer;
  ws->buflen = ctx->buflen;
  if (ws->buflen <= 0)
    {
      return -E2BIG;
    }

#ifdef CONFIG_WEBCLIENT_PROXY
  if (ctx->proxy != NULL)
    {
      ret = webclient_parse_proxy(ctx->proxy, &ws->server[1]);
      if (ret < 0)
        {
          nerr("ERROR: Malformed or unsupported proxy setting\n");
          return ret;
        }
    }
#endif

  if ((ctx->flags & WEBCLIENT_FLAG_TUNNEL) == 0)
    {
      ret = webclient_parse_url(ctx->url, ws->server, &ws->path, &other);
      if (ret < 0)
        {
          nwarn("WARNING: Malformed URL\n");
          return ret;
        }

      /* The path has to fit in the buffer, as a part of the request */

      size = CONFIG_WEBCLIENT_MAXFILENAME - 1;
      if (size > ws->buflen)
        {
          size = ws->buflen;
        }

      /* The URL can be in the buffer, where the request will be.  And
       * without blocking the application needs it only for the first call.
       */

      if (WGET_NONBLOCKING(ctx) ||
          (uintptr_t)ws->path - (uintptr_t)ws->buffer < ws->buflen)
        {
          ret = wget_own_path(ws);
          if (ret > 0 && (size_t)ret >= size)
            {
              ret = -E2BIG;
            }
        }
      else
        {
          /* This is only the check: nothing else uses the buffer yet */

          ret = webclient_copy_path(ws->buffer, size, ws->path);
        }

      if (ret < 0)
        {
          return ret;
        }
    }

  return 0;
}

/****************************************************************************
 * Name: state_start
 *
 * Description:
 *   Begin with a new connection: the first one, or one after a redirection.
 *
 ****************************************************************************/

static int state_start(FAR struct webclient_context *ctx,
                       FAR struct wget_s *ws)
{
#ifdef CONFIG_WEBCLIENT_TLS
  FAR struct webclient_conn_s *conn = ws->conn;

  conn->tls = ws->server->https;
  if (conn->tls)
    {
      if (ctx->tls_ops == NULL)
        {
          nerr("ERROR: unsupported scheme: https\n");
          return -ENOTSUP;
        }

#if defined(CONFIG_WEBCLIENT_NET_LOCAL)
      if (ctx->unix_socket_path != NULL)
        {
          nerr("ERROR: TLS on AF_LOCAL socket is not implemented\n");
          return -ENOTSUP;
        }
#endif

      conn->tls_ops = ctx->tls_ops;
      conn->tls_ctx = ctx->tls_ctx;
#ifdef CONFIG_WEBCLIENT_PROXY
      if (ctx->proxy != NULL)
        {
          /* First CONNECT without TLS, and then TLS in the tunnel */

          if (ctx->tls_ops->init_connection == NULL)
            {
              nerr("ERROR: TLS over proxy is not implemented\n");
              return -ENOTSUP;
            }

          conn->tls         = false;
          ws->connect_proxy = true;
        }
#endif
    }
#else
  if (ws->server->https)
    {
      nerr("ERROR: CONFIG_WEBCLIENT_TLS is not set\n");
      return -ENOTSUP;
    }
#endif

  ws->state = WEBCLIENT_STATE_CONNECT;
  return WGET_TLS(ws->conn) ? 0 : webclient_open_socket(ctx, ws);
}

/****************************************************************************
 * Name: state_connect
 *
 * Description:
 *   Connect to the server or to the proxy.
 *
 ****************************************************************************/

static int state_connect(FAR struct webclient_context *ctx,
                         FAR struct wget_s *ws)
{
  int ret = webclient_connect(ctx, ws);

  if (ret < 0)
    {
      nerr("ERROR: connect failed: %d\n", -ret);
      return ret;
    }

  ws->state = WEBCLIENT_STATE_REQUEST;
  return 0;
}

#ifdef WGET_HAVE_TLS_TUNNEL
/****************************************************************************
 * Name: state_tunnel
 *
 * Description:
 *   The proxy is ready: connect to the server in the tunnel.
 *
 ****************************************************************************/

static int state_tunnel(FAR struct webclient_context *ctx,
                        FAR struct wget_s *ws)
{
  int ret = webclient_connect_tunnel(ctx, ws);

  if (ret < 0)
    {
      nerr("ERROR: TLS in the tunnel failed: %d\n", -ret);
      return ret;
    }

  ws->connect_proxy = false;
  ws->state         = WEBCLIENT_STATE_REQUEST;
  return 0;
}
#endif

/****************************************************************************
 * Name: state_request
 *
 * Description:
 *   Write the request line and the headers, and prepare the parser for the
 *   answer.
 *
 ****************************************************************************/

static int state_request(FAR struct webclient_context *ctx,
                         FAR struct wget_s *ws)
{
  unsigned int flags = 0;

  if (WGET_CONNECT_PROXY(ws) || (ctx->flags & WEBCLIENT_FLAG_TUNNEL) != 0)
    {
      flags = WEBCLIENT_PARSER_CONNECT;
    }
  else if (strcmp(ctx->method, "HEAD") == 0)
    {
      flags = WEBCLIENT_PARSER_HEAD;
    }

  webclient_parser_init(&ws->parser, flags);
  ws->offset = 0;
  ws->datend = 0;
  ws->state  = WEBCLIENT_STATE_SEND;
  return webclient_write_request(ctx, ws);
}

#ifdef CONFIG_WEBCLIENT_UPLOAD
/****************************************************************************
 * Name: wget_get_body
 *
 * Description:
 *   Ask the application for the next part of the body.
 *
 ****************************************************************************/

static int wget_get_body(FAR struct webclient_context *ctx,
                         FAR struct wget_s *ws)
{
  FAR const void *data = ws->buffer;
  size_t size = ws->buflen;
  int ret;

  if (size > ws->body_left)
    {
      size = ws->body_left;
    }

  ret = ctx->body_callback(ws->buffer, &size, &data, ws->body_left,
                           ctx->body_callback_arg);
  if (ret < 0)
    {
      nerr("ERROR: body_callback failed: %d\n", -ret);
      return ret;
    }

  if (size == 0 || size > ws->body_left)
    {
      /* No data: asking again would not end.  This is also the result after
       * a redirection, if the body can be given only once.
       */

      nerr("ERROR: body_callback gave %zu bytes\n", size);
      return -EIO;
    }

  ninfo("Got %zu bytes body chunk / total remaining %zu bytes\n",
        size, ws->body_left);
  ws->send_data  = data;
  ws->send_len   = size;
  ws->body_left -= size;
  return 0;
}
#endif

/****************************************************************************
 * Name: state_send
 *
 * Description:
 *   Send the request line and the headers, and then the body.
 *
 ****************************************************************************/

static int state_send(FAR struct webclient_context *ctx,
                      FAR struct wget_s *ws)
{
  ssize_t ssz;

  if (ws->send_len == 0)
    {
#ifdef CONFIG_WEBCLIENT_UPLOAD
      if (ws->body_left > 0)
        {
          return wget_get_body(ctx, ws);
        }
#endif

      ninfo("Finished sending request\n");
      ws->state = WEBCLIENT_STATE_RECEIVE;
      return 0;
    }

  ssz = webclient_conn_send(ws->conn, ws->send_data, ws->send_len);
  if (ssz < 0)
    {
      nerr("ERROR: send failed: %zd\n", -ssz);
      return ssz;
    }

  DEBUGASSERT((size_t)ssz <= ws->send_len);
  ws->send_data += ssz;
  ws->send_len  -= ssz;
  return 0;
}

/****************************************************************************
 * Name: state_receive
 *
 * Description:
 *   Get the answer.  This continues until its end, until it is clear that we
 *   have been redirected, or until a tunnel is established.
 *
 ****************************************************************************/

static int state_receive(FAR struct webclient_context *ctx,
                         FAR struct wget_s *ws)
{
  size_t used;
  int ret;

  while (ws->state == WEBCLIENT_STATE_RECEIVE)
    {
      if (ws->event.type == WEBCLIENT_EVENT_NONE)
        {
          ret = webclient_parser_next(&ws->parser, ws->buffer + ws->offset,
                                      ws->datend - ws->offset, &used,
                                      &ws->event);
          if (ret < 0)
            {
              return ret;
            }

          ws->offset += used;
        }

      if (ws->event.type == WEBCLIENT_EVENT_NONE)
        {
          ret = wget_recv(ctx, ws);
        }
      else
        {
          ret = wget_event(ctx, ws);
        }

      if (ret != 0)
        {
          return ret;
        }

      ws->event.type = WEBCLIENT_EVENT_NONE;
    }

  return 0;
}

#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
/****************************************************************************
 * Name: state_redirect
 *
 * Description:
 *   Leave the connection.  The target is already the one of the Location
 *   header.
 *
 ****************************************************************************/

static int state_redirect(FAR struct webclient_context *ctx,
                          FAR struct wget_s *ws)
{
  ws->nredirect++;
  if (ws->nredirect > CONFIG_WEBCLIENT_MAXREDIRECT)
    {
      nerr("ERROR: too many redirects (%u)\n", ws->nredirect);
      return -ELOOP;
    }

  /* 303 (see other): another document, to get with GET (RFC 9110 15.4.4),
   * if the application does not decide it.
   */

  if (ctx->http_status == 303 && !wget_all_headers(ctx) &&
      strcmp(ctx->method, "HEAD") != 0)
    {
      ws->use_get = true;
    }

  webclient_conn_close(ws->conn);
  ws->need_conn_close = false;
  ws->got_location    = false;
  ws->state           = WEBCLIENT_STATE_START;
  return wget_check_body(ctx);
}
#else
#  define state_redirect(ctx, ws) (-ELOOP)
#endif

/****************************************************************************
 * Name: wget_state
 *
 * Description:
 *   Do the work of the current state.  Zero means to go on with the next
 *   one, which can be the same.  In the non-blocking mode, -EAGAIN,
 *   -EINPROGRESS and -EALREADY mean that the next call goes on here.
 *
 ****************************************************************************/

static int wget_state(FAR struct webclient_context *ctx,
                      FAR struct wget_s *ws)
{
  switch (ws->state)
    {
      case WEBCLIENT_STATE_START:
        return state_start(ctx, ws);

      case WEBCLIENT_STATE_CONNECT:
        return state_connect(ctx, ws);

#ifdef WGET_HAVE_TLS_TUNNEL
      case WEBCLIENT_STATE_TUNNEL:
        return state_tunnel(ctx, ws);
#endif

      case WEBCLIENT_STATE_REQUEST:
        return state_request(ctx, ws);

      case WEBCLIENT_STATE_SEND:
        return state_send(ctx, ws);

      case WEBCLIENT_STATE_RECEIVE:
        return state_receive(ctx, ws);

      default: /* WEBCLIENT_STATE_REDIRECT */
        return state_redirect(ctx, ws);
    }
}

/****************************************************************************
 * Name: wget_in_callback
 *
 * Description:
 *   After -EAGAIN: did a callback of the application return it?  Then there
 *   is an event that is not handled, or a part of the body to get.
 *
 ****************************************************************************/

static bool wget_in_callback(FAR const struct wget_s *ws)
{
  return ws->state == WEBCLIENT_STATE_RECEIVE ?
         ws->event.type != WEBCLIENT_EVENT_NONE :
         ws->state == WEBCLIENT_STATE_SEND && ws->send_len == 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webclient_perform
 *
 * Returned Value:
 *               0: if the operation completed successfully;
 *  Negative errno: On a failure
 *
 ****************************************************************************/

int webclient_perform(FAR struct webclient_context *ctx)
{
  FAR struct wget_s *ws;
  int ret = 0;

#ifdef CONFIG_DEBUG_ASSERTIONS
  DEBUGASSERT(ctx->state == WEBCLIENT_CONTEXT_STATE_INITIALIZED ||
              (ctx->state == WEBCLIENT_CONTEXT_STATE_IN_PROGRESS &&
               (ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0));
#endif

  if (ctx->ws == NULL)
    {
      ret = wget_init(ctx);
      if (ret != 0)
        {
          goto out;
        }
    }

  ws = ctx->ws;
  while (ret == 0 && ws->state < WEBCLIENT_STATE_DONE)
    {
      ret = wget_state(ctx, ws);
    }

  if (ret == 0 && ws->state == WEBCLIENT_STATE_TUNNEL_ESTABLISHED)
    {
      /* webclient_get_tunnel() takes the connection */

      _SET_STATE(ctx, WEBCLIENT_CONTEXT_STATE_TUNNEL_ESTABLISHED);
      return 0;
    }

  if (wget_waits(ctx, ret))
    {
      if (ret != -EAGAIN)
        {
          ws->conn->flags |= CONN_WANT_WRITE;
        }

      _SET_STATE(ctx, WEBCLIENT_CONTEXT_STATE_IN_PROGRESS);
      return -EAGAIN;
    }

  /* The end, with or without an error */

out:
  free_ws(ctx);
  _SET_STATE(ctx, WEBCLIENT_CONTEXT_STATE_DONE);
  return ret;
}

/****************************************************************************
 * Name: webclient_abort
 *
 * Description:
 *  This function is used to free the resources used by webclient_perform()
 *  in case of non blocking I/O.
 *
 *  After webclient_perform() returned -EAGAIN, the application can either
 *  retry the operation by calling webclient_perform() again or abort
 *  the operation by calling this function.
 *
 ****************************************************************************/

void webclient_abort(FAR struct webclient_context *ctx)
{
  _CHECK_STATE(ctx, WEBCLIENT_CONTEXT_STATE_IN_PROGRESS);
  DEBUGASSERT((ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0);

  struct wget_s *ws = ctx->ws;

  if (ws == NULL)
    {
      return;
    }

  free_ws(ctx);
  _SET_STATE(ctx, WEBCLIENT_CONTEXT_STATE_ABORTED);
}

/****************************************************************************
 * Name: webclient_set_defaults
 ****************************************************************************/

void webclient_set_defaults(FAR struct webclient_context *ctx)
{
  memset(ctx, 0, sizeof(*ctx));
  ctx->protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  ctx->method = "GET";
  ctx->timeout_sec = CONFIG_WEBCLIENT_TIMEOUT;
  _SET_STATE(ctx, WEBCLIENT_CONTEXT_STATE_INITIALIZED);
}

/****************************************************************************
 * Name: webclient_set_static_body
 ****************************************************************************/

void webclient_set_static_body(FAR struct webclient_context *ctx,
                               FAR const void *body,
                               size_t bodylen)
{
  _CHECK_STATE(ctx, WEBCLIENT_CONTEXT_STATE_INITIALIZED);

#ifdef CONFIG_WEBCLIENT_UPLOAD
  ctx->body_callback = webclient_static_body_func;
#endif
  ctx->body_callback_arg = (void *)body; /* discard const */
  ctx->bodylen = bodylen;
}

/****************************************************************************
 * Name: webclient_get_poll_info
 *
 * Description:
 *   This function retrieves the information necessary
 *   to wait for events when using non blocking I/O.
 *
 *   When using WEBCLIENT_FLAG_NON_BLOCKING, webclient_perform() can
 *   return -EAGAIN when it would otherwise block for I/O.
 *   In that case, the application can use this function to
 *   get the information necessary to wait for the I/O events
 *   using poll()/select(), by populating the the given
 *   webclient_poll_info structure with the information.
 *
 *   If it was a callback of the application that returned -EAGAIN, the
 *   flags are 0: the connection has nothing to wait for.
 *
 *   The following is an example to use this function to handle EAGAIN.
 *
 *        retry:
 *          ret = webclient_perform(&ctx);
 *          if (ret == -EAGAIN)
 *            {
 *              struct webclient_poll_info info;
 *              struct pollfd pfd;
 *
 *              ret = webclient_get_poll_info(&ctx, &info);
 *              if (ret != 0)
 *                {
 *                  ...
 *                }
 *
 *              memset(&pfd, 0, sizeof(pfd));
 *              pfd.fd = info.fd;
 *              if ((info.flags & WEBCLIENT_POLL_INFO_WANT_READ) != 0)
 *                {
 *                  pfd.events |= POLLIN;
 *                }
 *
 *              if ((info.flags & WEBCLIENT_POLL_INFO_WANT_WRITE) != 0)
 *                {
 *                  pfd.events |= POLLOUT;
 *                }
 *
 *              ret = poll(&pfd, 1, -1);
 *              if (ret != 0)
 *                {
 *                  ...
 *                }
 *
 *              goto retry;
 *            }
 *
 ****************************************************************************/

int webclient_get_poll_info(FAR struct webclient_context *ctx,
                             FAR struct webclient_poll_info *info)
{
  struct wget_s *ws;
  struct webclient_conn_s *conn;
  int ret = 0;

  _CHECK_STATE(ctx, WEBCLIENT_CONTEXT_STATE_IN_PROGRESS);
  DEBUGASSERT((ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0);

  ws = ctx->ws;
  if (ws == NULL)
    {
      return -EINVAL;
    }

  conn = ws->conn;
  if (WGET_TLS(conn))
    {
      /* ctx->tls_ctx can already be the one of the next connection */

      ret = conn->tls_ops->get_poll_info(conn->tls_ctx, conn->tls_conn,
                                         info);
    }
  else
    {
      info->fd = conn->sockfd;
      info->flags = conn->flags & (CONN_WANT_READ | CONN_WANT_WRITE);
      conn->flags &= ~(CONN_WANT_READ | CONN_WANT_WRITE);
    }

  if (wget_in_callback(ws))
    {
      info->flags = 0;
    }

  return ret;
}

/****************************************************************************
 * Name: webclient_get_tunnel
 *
 * Description:
 *   This function is used to get the webclient_conn_s, which describes
 *   the tunneled connection.
 *
 *   This function should be used exactly once after a successful
 *   call of webclient_perform with WEBCLIENT_FLAG_TUNNEL, with
 *   http_status 2xx.
 *
 *   This function also disposes the given webclient_context.
 *   The context will be invalid after a call of this function.
 *
 *   It's the caller's responsibility to close the returned
 *   webclient_conn_s, either using webclient_conn_close() or
 *   using the internal knowledge about the structure. (E.g.
 *   It's sometimes convenient/efficient for the caller to
 *   only keep conn->sockfd descriptor and free the rest of the
 *   structure using webclient_conn_free(). In that case, it will
 *   need to close() the descriptor after finishing on it.)
 *
 *   It's the caller's responsibility to free the returned
 *   webclient_conn_s using webclient_conn_free().
 *
 ****************************************************************************/

void webclient_get_tunnel(FAR struct webclient_context *ctx,
                          FAR struct webclient_conn_s **connp)
{
  struct wget_s *ws;
  struct webclient_conn_s *conn;

  _CHECK_STATE(ctx, WEBCLIENT_CONTEXT_STATE_TUNNEL_ESTABLISHED);
  DEBUGASSERT(ctx->http_status / 100 == 2);
  ws = ctx->ws;
  DEBUGASSERT(ws != NULL);
  conn = ws->conn;
  DEBUGASSERT(conn != NULL);
  *connp = conn;
  ws->conn = NULL;
  free_ws(ctx);
  _SET_STATE(ctx, WEBCLIENT_CONTEXT_STATE_DONE);
}
