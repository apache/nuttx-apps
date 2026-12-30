/****************************************************************************
 * apps/netutils/webclient_ng/webclient_request.c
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
#include <nuttx/version.h>

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "webclient_internal.h"

#ifndef CONFIG_NSH_WGET_USERAGENT
#  if CONFIG_VERSION_MAJOR != 0 || CONFIG_VERSION_MINOR != 0
#    define CONFIG_NSH_WGET_USERAGENT \
     "NuttX/" CONFIG_VERSION_STRING " (; http://www.nuttx.org/)"
#  else
#    define CONFIG_NSH_WGET_USERAGENT \
    "NuttX/6.xx.x (; http://www.nuttx.org/)"
#  endif
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_useragent[] =
  "User-Agent: "
  CONFIG_NSH_WGET_USERAGENT
  "\r\n\r\n";

static const char g_crlf[] = "\r\n";

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: put
 *
 * Description:
 *   Append a text to the request.  'send_len' is the length until now.  If
 *   the buffer is too small, it becomes 'buflen' and stays so.
 *
 ****************************************************************************/

static void put(FAR struct wget_s *ws, FAR const char *text)
{
  size_t len = strlen(text);

  if (len >= ws->buflen - ws->send_len)
    {
      ws->send_len = ws->buflen;
      return;
    }

  memcpy(ws->buffer + ws->send_len, text, len);
  ws->send_len += len;
}

/****************************************************************************
 * Name: put_number
 *
 * Description:
 *   Append a number.
 *
 ****************************************************************************/

static void put_number(FAR struct wget_s *ws, size_t number)
{
  char text[sizeof("18446744073709551615")];

  snprintf(text, sizeof(text), "%zu", number);
  put(ws, text);
}

/****************************************************************************
 * Name: put_server
 *
 * Description:
 *   Append a name and a port.
 *
 ****************************************************************************/

static void put_server(FAR struct wget_s *ws, FAR const char *hostname,
                       uint16_t port)
{
  put(ws, hostname);
  put(ws, ":");
  put_number(ws, port);
}

/****************************************************************************
 * Name: only_for_server
 *
 * Description:
 *   Is this header of the application only for the server of its URL?  Then
 *   it is not sent after a redirection to another one (RFC 9110 15.4).  What
 *   is for the proxy belongs to proxy_headers, which are always sent to it.
 *
 ****************************************************************************/

static bool only_for_server(FAR const char *header)
{
  return webclient_header_is(header, "Authorization") ||
         webclient_header_is(header, "Proxy-Authorization") ||
         webclient_header_is(header, "Cookie");
}

/****************************************************************************
 * Name: only_for_body
 *
 * Description:
 *   Does this header of the application describe the body?  Then it is not
 *   sent if a redirection has removed that (RFC 9110 15.4).
 *
 ****************************************************************************/

static bool only_for_body(FAR const char *header)
{
  return strncasecmp(header, "Content-", 8) == 0 ||
         webclient_header_is(header, "Transfer-Encoding");
}

#ifdef CONFIG_WEBCLIENT_UPLOAD
/****************************************************************************
 * Name: needs_length
 *
 * Description:
 *   A request with one of these methods and without a body says so
 *   (RFC 9110 8.6), if the application does not do it.
 *
 ****************************************************************************/

static bool needs_length(FAR const struct webclient_context *ctx,
                         FAR const char *method)
{
  unsigned int i;

  if (strcmp(method, "POST") != 0 && strcmp(method, "PUT") != 0 &&
      strcmp(method, "PATCH") != 0)
    {
      return false;
    }

  for (i = 0; i < ctx->nheaders; i++)
    {
      if (webclient_header_is(ctx->headers[i], "Content-Length") ||
          webclient_header_is(ctx->headers[i], "Transfer-Encoding"))
        {
          return false;
        }
    }

  return true;
}
#endif

/****************************************************************************
 * Name: put_headers
 *
 * Description:
 *   Append headers of the application, but only the ones that are still
 *   correct after a redirection.
 *
 ****************************************************************************/

static void put_headers(FAR struct wget_s *ws,
                        FAR const char * FAR const *headers,
                        unsigned int nheaders, bool other_server)
{
  unsigned int i;

  for (i = 0; i < nheaders; i++)
    {
      if ((!other_server || !only_for_server(headers[i])) &&
          (!WGET_USE_GET(ws) || !only_for_body(headers[i])))
        {
          put(ws, headers[i]);
          put(ws, g_crlf);
        }
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: webclient_write_request
 *
 * Description:
 *   Write the request line and the headers to the buffer, as the next data
 *   to send.
 *
 *   - headers go to the server, and proxy_headers to the proxy.  A proxy
 *     without a tunnel gets both.
 *   - Host has the same server as the target of the request, with its port
 *     if this is not the default one (RFC 9110 7.2).  A proxy replaces it by
 *     the one of the target (RFC 9112 3.2.2).
 *
 * Returned Value:
 *   Zero (OK), or a negated errno value: -E2BIG if the buffer is too small.
 *
 ****************************************************************************/

int webclient_write_request(FAR const struct webclient_context *ctx,
                            FAR struct wget_s *ws)
{
  FAR const struct wget_server_s *server = ws->server;
  FAR const char *hostname = server->hostname;
  FAR const char *method = ctx->method;
  uint16_t port = server->port;
  bool tunnel = WGET_CONNECT_PROXY(ws);
  bool proxy = ctx->proxy != NULL && !server->https;
  int ret;

  ws->send_data = ws->buffer;
  ws->send_len  = 0;
  ws->body_left = ctx->bodylen;

  if ((ctx->flags & WEBCLIENT_FLAG_TUNNEL) != 0)
    {
      tunnel   = true;
      hostname = ctx->tunnel_target_host;
      port     = ctx->tunnel_target_port;
    }
  else if (tunnel)
    {
      method        = "CONNECT";
      ws->body_left = 0;
    }
  else if (WGET_USE_GET(ws))
    {
      method        = "GET";
      ws->body_left = 0;
    }

  /* The target has three forms (RFC 9112 3.2) */

  put(ws, method);
  put(ws, " ");
  if (tunnel)
    {
      put_server(ws, hostname, port);
    }
  else
    {
      if (proxy)
        {
          put(ws, "http://");
          put_server(ws, hostname, port);
        }

      put(ws, "/");
      ret = webclient_copy_path(ws->buffer + ws->send_len,
                                ws->buflen - ws->send_len, ws->path);
      if (ret < 0)
        {
          return ret;
        }

      ws->send_len += ret;
    }

  switch (ctx->protocol_version)
    {
      case WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0:
        put(ws, " HTTP/1.0\r\nhost: ");
        break;

      case WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1:
        put(ws, " HTTP/1.1\r\nhost: ");
        break;

      default:
        return -EINVAL;
    }

  if (tunnel || port != (server->https ? 443 : 80))
    {
      put_server(ws, hostname, port);
    }
  else
    {
      put(ws, hostname);
    }

  put(ws, g_crlf);
  if (!tunnel)
    {
      put_headers(ws, ctx->headers, ctx->nheaders, WGET_OTHER_SERVER(ws));
    }

  if (tunnel || proxy)
    {
      put_headers(ws, ctx->proxy_headers, ctx->proxy_nheaders, false);
    }

#ifdef CONFIG_WEBCLIENT_UPLOAD
  if (ws->body_left > 0 || needs_length(ctx, method))
    {
      put(ws, "Content-Length: ");
      put_number(ws, ws->body_left);
      put(ws, g_crlf);
    }
#endif

  if (ctx->protocol_version == WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1)
    {
      /* We don't implement persistent connections. */

      put(ws, "Connection: close\r\n");
    }

  put(ws, g_useragent);
  return ws->send_len < ws->buflen ? 0 : -E2BIG;
}
