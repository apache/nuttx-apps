/****************************************************************************
 * apps/netutils/httpserver/http_server.c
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

#include <sys/param.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <nuttx/debug.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "netutils/http_server.h"
#include "netutils/webcommon.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define HTTP_NCONN     CONFIG_NETUTILS_HTTPSERVER_NCONN
#define HTTP_BUFSIZE   CONFIG_NETUTILS_HTTPSERVER_BUFSIZE
#define HTTP_TIMEOUT   CONFIG_NETUTILS_HTTPSERVER_TIMEOUT

/* The place for the headers of a response, in the buffer of a connection */

#define HTTP_HEADSIZE  192

/* The least memory that a handler gets */

#define HTTP_MINBODY   64

/* The time to wait for the FIN of the client, in seconds */

#define HTTP_LINGER    2

/* The time for the first data of a new client, in seconds, when others wait
 * for its connection.
 */

#define HTTP_GRACE     2

/* Without write buffers, send() waits for the ACK of all the data, even with
 * a non-blocking socket.  Send less in each call, to serve other clients in
 * between, and give up when a client does not receive: after a timeout there
 * is no way to know how much was sent.
 */

#if defined(CONFIG_NET_TCP) && !defined(CONFIG_NET_TCP_NO_STACK) && \
    !defined(CONFIG_NET_TCP_WRITE_BUFFERS)
#  define HTTP_SENDWAITS
#  define HTTP_SENDSIZE 2048
#endif

/* Flags of a connection */

#define HTTP_CLOSE     (1 << 0)  /* Close it after this response */
#define HTTP_HEAD      (1 << 1)  /* The method is HEAD */
#define HTTP_V10       (1 << 2)  /* The request is of HTTP/1.0 */
#define HTTP_HOST      (1 << 3)  /* There was a Host header */
#define HTTP_LENGTH    (1 << 4)  /* There was a Content-Length header */
#define HTTP_CONTINUE  (1 << 5)  /* The client waits for a "100" status */
#define HTTP_CALLED    (1 << 6)  /* The handler waits for the last event */
#define HTTP_STARTED   (1 << 7)  /* The headers of the response were sent */

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum http_state_e
{
  HTTP_STATE_NEW = 0,            /* Nothing received of the first request */
  HTTP_STATE_IDLE,               /* Nothing received of another request */
  HTTP_STATE_REQUEST,
  HTTP_STATE_HEADERS,
  HTTP_STATE_BODY,
  HTTP_STATE_SEND,
  HTTP_STATE_LINGER              /* Wait for the client to close */
};

struct http_out_s
{
  FAR const char *data;
  size_t len;
};

struct http_conn_s
{
  struct http_request_s req;
  struct webcommon_line_s line;
  struct http_out_s out[3];      /* The headers, the body, and its end */
  FAR const struct http_resource_s *res;
  uintmax_t remaining;           /* What is missing of the request body */
  time_t deadline;
  int sd;
  uint8_t state;
  uint8_t flags;
  bool more;                     /* The handler has more to send */

  /* The path and the query of the request, as strings, and then: a line of
   * the headers; or the headers of the response, in HTTP_HEADSIZE bytes, and
   * the memory for the handler.
   */

  uint16_t urlsize;
  char buffer[HTTP_BUFSIZE];
};

struct http_server_s
{
  FAR const struct http_server_config_s *config;
  int sd;
  struct pollfd fds[HTTP_NCONN + 1];
  struct http_conn_s conns[HTTP_NCONN];
  char rxbuf[HTTP_BUFSIZE / 2];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* In the order of the bits HTTP_GET, HTTP_POST, ... */

static const char g_methods[][7] =
{
  "GET", "POST", "PUT", "DELETE"
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_now
 ****************************************************************************/

static time_t http_now(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec;
}

/****************************************************************************
 * Name: http_reset
 *
 * Description:
 *   Prepare a connection for the next request.
 *
 ****************************************************************************/

static void http_reset(FAR struct http_conn_s *conn)
{
  memset(&conn->req, 0, sizeof(conn->req));
  conn->state     = HTTP_STATE_IDLE;
  conn->flags     = 0;
  conn->more      = false;
  conn->remaining = 0;
  conn->deadline  = http_now() + HTTP_TIMEOUT;
  webcommon_line_init(&conn->line, conn->buffer, sizeof(conn->buffer));
}

/****************************************************************************
 * Name: http_end
 *
 * Description:
 *   Tell the handler that this request ended.
 *
 ****************************************************************************/

static void http_end(FAR struct http_conn_s *conn, enum http_event_e event)
{
  struct http_response_s resp;

  if ((conn->flags & HTTP_CALLED) != 0)
    {
      conn->flags &= ~HTTP_CALLED;
      memset(&resp, 0, sizeof(resp));
      conn->req.data = NULL;
      conn->req.len  = 0;
      conn->res->handler(&conn->req, event, &resp);
    }
}

/****************************************************************************
 * Name: http_close
 ****************************************************************************/

static void http_close(FAR struct http_conn_s *conn)
{
  http_end(conn, HTTP_EVENT_ABORTED);
  close(conn->sd);
  conn->sd = -1;
}

/****************************************************************************
 * Name: http_linger
 *
 * Description:
 *   Close a connection after a response.  If close() is called with data to
 *   receive, the client can get a reset before it reads the response.  So
 *   send the FIN, and receive up to the FIN of the client.
 *
 ****************************************************************************/

static int http_linger(FAR struct http_conn_s *conn)
{
  if (shutdown(conn->sd, SHUT_WR) < 0)
    {
      return -errno;
    }

  conn->state    = HTTP_STATE_LINGER;
  conn->deadline = http_now() + HTTP_LINGER;
  return 0;
}

/****************************************************************************
 * Name: http_respond
 *
 * Description:
 *   Prepare the headers, if they were not sent, and a part of the body.
 *
 ****************************************************************************/

static int http_respond(FAR struct http_conn_s *conn,
                        FAR const struct http_response_s *resp,
                        FAR const char *encoding)
{
  FAR struct http_out_s *out = conn->out;
  FAR char *head = &conn->buffer[conn->urlsize];
  size_t len = resp->len;
  bool more = resp->more && len > 0;
  int n = 0;

  memset(out, 0, sizeof(conn->out));

  if ((conn->flags & HTTP_STARTED) == 0)
    {
      /* The end of a body with no known length is the last chunk or, with
       * HTTP/1.0, the end of the connection.
       */

      n = snprintf(head, HTTP_HEADSIZE,
                   "HTTP/1.1 %u \r\n%s%s%s%s%s%s%s%s%s", resp->status,
                   resp->type != NULL ? "Content-Type: " : "",
                   resp->type != NULL ? resp->type : "",
                   resp->type != NULL ? "\r\n" : "",
                   encoding != NULL ? "Content-Encoding: " : "",
                   encoding != NULL ? encoding : "",
                   encoding != NULL ? "\r\n" : "",
                   resp->headers != NULL ? resp->headers : "",
                   resp->status == 401 ?
                   "WWW-Authenticate: Basic realm=\"NuttX\"\r\n" : "",
                   (conn->flags & HTTP_CLOSE) != 0 ?
                   "Connection: close\r\n" : "");

      if (n < HTTP_HEADSIZE)
        {
          if (!more)
            {
              n += snprintf(&head[n], HTTP_HEADSIZE - n,
                            resp->status == 204 ? "\r\n" :
                            "Content-Length: %zu\r\n\r\n", len);
            }
          else
            {
              n += snprintf(&head[n], HTTP_HEADSIZE - n,
                            (conn->flags & HTTP_V10) != 0 ? "\r\n" :
                            "Transfer-Encoding: chunked\r\n\r\n");
            }
        }
    }

  if ((conn->flags & HTTP_HEAD) != 0)
    {
      more = false;
      len  = 0;
    }
  else if ((conn->flags & HTTP_V10) == 0 &&
           (more || (conn->flags & HTTP_STARTED) != 0))
    {
      if (len > 0 && n < HTTP_HEADSIZE)
        {
          n += snprintf(&head[n], HTTP_HEADSIZE - n, "%zx\r\n", len);
        }

      out[2].data = "\r\n0\r\n\r\n";
      out[2].len  = more ? 2 : 7;
      if (len == 0)
        {
          out[2].data += 2;
          out[2].len  -= 2;
        }
    }

  if (n >= HTTP_HEADSIZE)
    {
      nerr("ERROR: The headers of the response are too long\n");
      return -E2BIG;
    }

  out[0].data = head;
  out[0].len  = n;
  out[1].data = resp->body;
  out[1].len  = len;

  /* Send the headers and a body that follows them with only one call */

  if (len > 0 && resp->body == &head[HTTP_HEADSIZE])
    {
      memmove(&head[HTTP_HEADSIZE - n], head, n);
      out[0].data = &head[HTTP_HEADSIZE - n];
      out[0].len  = n + len;
      out[1].len  = 0;
    }

  conn->more      = more;
  conn->flags    |= HTTP_STARTED;
  conn->state     = HTTP_STATE_SEND;
  conn->deadline  = http_now() + HTTP_TIMEOUT;
  return 0;
}

/****************************************************************************
 * Name: http_refuse
 *
 * Description:
 *   Send a response with an error.
 *
 ****************************************************************************/

static int http_refuse(FAR struct http_conn_s *conn, int status)
{
  struct http_response_s resp;
  FAR char *allow = &conn->buffer[HTTP_HEADSIZE + HTTP_MINBODY];
  size_t len;
  size_t i;

  http_end(conn, HTTP_EVENT_ABORTED);
  if ((conn->flags & HTTP_STARTED) != 0)
    {
      return -EIO;
    }

  /* The rest of this request would be taken as the next one */

  if (conn->state != HTTP_STATE_HEADERS || conn->req.total > 0)
    {
      conn->flags |= HTTP_CLOSE;
    }

  /* There may be no URL, or one that takes the whole buffer */

  conn->urlsize = 0;
  memset(&resp, 0, sizeof(resp));
  resp.status   = status;
  resp.type     = "text/plain";
  resp.body     = &conn->buffer[HTTP_HEADSIZE];
  resp.len      = snprintf(&conn->buffer[HTTP_HEADSIZE], HTTP_MINBODY,
                           "HTTP error %d\n", status);

  /* The callback for the headers can also refuse an unknown path */

  if (status == 405 && conn->res != NULL)
    {
      len = strlcpy(allow, "Allow:", HTTP_MINBODY);
      for (i = 0; i < nitems(g_methods); i++)
        {
          if ((conn->res->methods & (1 << i)) != 0)
            {
              len += snprintf(&allow[len], HTTP_MINBODY - len, "%s %s",
                              allow[len - 1] == ':' ? "" : ",",
                              g_methods[i]);
            }
        }

      strlcpy(&allow[len], "\r\n", HTTP_MINBODY - len);
      resp.headers = allow;
    }

  return http_respond(conn, &resp, NULL);
}

/****************************************************************************
 * Name: http_call
 *
 * Description:
 *   Call the handler of a dynamic resource.
 *
 ****************************************************************************/

static int http_call(FAR struct http_conn_s *conn, enum http_event_e event,
                     FAR const char *data, size_t len)
{
  struct http_response_s resp;
  size_t used = conn->urlsize + HTTP_HEADSIZE;
  int ret;

  memset(&resp, 0, sizeof(resp));
  resp.status    = 200;
  resp.buffer    = &conn->buffer[used];
  resp.buflen    = sizeof(conn->buffer) - used;
  conn->req.data = data;
  conn->req.len  = len;
  conn->flags   |= HTTP_CALLED;

  ret = conn->res->handler(&conn->req, event, &resp);
  if (ret != 0)
    {
      return http_refuse(conn, ret > 0 ? ret : 500);
    }

  return event == HTTP_EVENT_MORE ? 0 : http_respond(conn, &resp, NULL);
}

/****************************************************************************
 * Name: http_decode
 *
 * Description:
 *   Decode the %XX of a path, in place.  A '+' is not a space in a path.
 *
 ****************************************************************************/

static int http_decode(FAR char *path)
{
  FAR char *dest = path;
  uintmax_t value;
  char hex[3];

  while (*path != '\0')
    {
      if (*path != '%')
        {
          *dest++ = *path++;
          continue;
        }

      strlcpy(hex, path + 1, sizeof(hex));
      if (strlen(hex) != 2 || webcommon_parsenum(hex, 16, &value) < 0 ||
          value == 0)
        {
          return 400;
        }

      *dest++ = value;
      path   += 3;
    }

  *dest = '\0';
  return 0;
}

/****************************************************************************
 * Name: http_find
 ****************************************************************************/

static FAR const struct http_resource_s *
http_find(FAR const struct http_server_config_s *config,
          FAR const char *path)
{
  FAR const struct http_resource_s *res;
  size_t len;
  size_t i;

  for (i = 0; i < config->nresources; i++)
    {
      res = &config->resources[i];
      len = strlen(res->path);
      if (len > 0 && res->path[len - 1] == '*' ?
          strncmp(res->path, path, len - 1) == 0 :
          strcmp(res->path, path) == 0)
        {
          return res;
        }
    }

  return NULL;
}

/****************************************************************************
 * Name: http_parse_request
 *
 * Description:
 *   Parse the request line, which is something like:
 *
 *     GET /path?query HTTP/1.1
 *
 * Returned Value:
 *   Zero (OK) on success, or the HTTP status of the error.
 *
 ****************************************************************************/

static int http_parse_request(FAR struct http_server_s *server,
                              FAR struct http_conn_s *conn)
{
  FAR char *target;
  FAR char *version;
  FAR char *query;
  size_t size;
  size_t i;

  target = strchr(conn->buffer, ' ');
  if (target == NULL)
    {
      return 400;
    }

  *target++ = '\0';
  version = strchr(target, ' ');
  if (version == NULL)
    {
      return 400;
    }

  *version++ = '\0';
  if (strncmp(version, "HTTP/", 5) != 0)
    {
      return 400;
    }

  if (strcmp(version, "HTTP/1.0") == 0)
    {
      conn->flags |= HTTP_V10 | HTTP_CLOSE;
    }
  else if (strcmp(version, "HTTP/1.1") != 0)
    {
      return 505;
    }

  if (strcmp(conn->buffer, "HEAD") == 0)
    {
      conn->flags     |= HTTP_HEAD;
      conn->req.method = HTTP_GET;
    }

  for (i = 0; i < nitems(g_methods); i++)
    {
      if (strcmp(conn->buffer, g_methods[i]) == 0)
        {
          conn->req.method = 1 << i;
        }
    }

  if (conn->req.method == 0)
    {
      return 501;
    }

  /* Only the path matters in the absolute form, which proxies receive */

  if (strncasecmp(target, "http://", 7) == 0)
    {
      target += 7;
      target += strcspn(target, "/");
    }

  if (*target != '/')
    {
      return 400;
    }

  /* From now on, the buffer has the path, the query, and free space */

  size = strlen(target) + 1;
  if (size + HTTP_HEADSIZE + HTTP_MINBODY > sizeof(conn->buffer))
    {
      return 414;
    }

  memmove(conn->buffer, target, size);
  conn->urlsize = size;

  query = &conn->buffer[strcspn(conn->buffer, "?")];
  if (*query != '\0')
    {
      *query++ = '\0';
    }

  conn->req.path  = conn->buffer;
  conn->req.query = query;
  if (http_decode(conn->buffer) != 0)
    {
      return 400;
    }

  conn->res = http_find(server->config, conn->buffer);
  if (conn->res != NULL)
    {
      conn->req.arg = conn->res->arg;
    }

  webcommon_line_init(&conn->line, &conn->buffer[size],
                      sizeof(conn->buffer) - size);
  conn->state = HTTP_STATE_HEADERS;
  return 0;
}

/****************************************************************************
 * Name: http_parse_header
 *
 * Returned Value:
 *   Zero (OK) on success, or the HTTP status of the error.
 *
 ****************************************************************************/

static int http_parse_header(FAR struct http_server_s *server,
                             FAR struct http_conn_s *conn, bool truncated)
{
  FAR char *line = conn->line.buffer;
  FAR char *value;
  size_t len = strcspn(line, ": \t");
  int ret;

  /* No space is valid before the colon: some program between the client and
   * this server may see another header there.
   */

  if (len == 0 || line[len] != ':')
    {
      return truncated ? 431 : 400;
    }

  if (server->config->header != NULL)
    {
      ret = truncated ? 431 : server->config->header(&conn->req, line);
      if (ret != 0)
        {
          return ret;
        }
    }

  if ((value = webcommon_header(line, "host")) != NULL)
    {
      if ((conn->flags & HTTP_HOST) != 0)
        {
          return 400;
        }

      conn->flags |= HTTP_HOST;
    }
  else if ((value = webcommon_header(line, "content-length")) != NULL)
    {
      if (truncated || (conn->flags & HTTP_LENGTH) != 0 ||
          webcommon_parsenum(value, 10, &conn->req.total) < 0)
        {
          return 400;
        }

      conn->flags |= HTTP_LENGTH;
    }
  else if (webcommon_header(line, "transfer-encoding") != NULL)
    {
      /* Clients only need it if they do not know the length */

      return 501;
    }
  else if ((value = webcommon_header(line, "connection")) != NULL)
    {
      if (strcasestr(value, "close") != NULL)
        {
          conn->flags |= HTTP_CLOSE;
        }
    }
  else if ((value = webcommon_header(line, "expect")) != NULL)
    {
      if (strcasecmp(value, "100-continue") == 0)
        {
          conn->flags |= HTTP_CONTINUE;
        }
    }

  return 0;
}

/****************************************************************************
 * Name: http_begin
 *
 * Description:
 *   All the headers were received: use the resource.
 *
 * Returned Value:
 *   Zero (OK) on success; the HTTP status of an error of the request; or a
 *   negated errno value to close the connection.
 *
 ****************************************************************************/

static int http_begin(FAR struct http_server_s *server,
                      FAR struct http_conn_s *conn)
{
  static const char cont[] = "HTTP/1.1 100 \r\n\r\n";

  FAR const struct http_resource_s *res = conn->res;
  struct http_response_s resp;
  int ret;

  if ((conn->flags & (HTTP_V10 | HTTP_HOST)) == 0)
    {
      return 400;
    }

  if (server->config->header != NULL)
    {
      ret = server->config->header(&conn->req, NULL);
      if (ret != 0)
        {
          return ret;
        }
    }

  if (res == NULL)
    {
      return 404;
    }

  if ((res->methods & conn->req.method) == 0)
    {
      return 405;
    }

  if (res->handler == NULL)
    {
      if (conn->req.total > 0)
        {
          return 413;
        }

      memset(&resp, 0, sizeof(resp));
      resp.status = 200;
      resp.type   = res->type;
      resp.body   = res->data;
      resp.len    = res->len;
      return http_respond(conn, &resp, res->encoding);
    }

  conn->remaining = conn->req.total;
  if (conn->remaining == 0)
    {
      return http_call(conn, HTTP_EVENT_FINAL, NULL, 0);
    }

  if ((conn->flags & HTTP_CONTINUE) != 0 &&
      send(conn->sd, cont, sizeof(cont) - 1,
           MSG_NOSIGNAL) != sizeof(cont) - 1)
    {
      return -EIO;
    }

  conn->state = HTTP_STATE_BODY;
  return 0;
}

/****************************************************************************
 * Name: http_input
 *
 * Description:
 *   Use the data that came from a client.  It can stop anywhere.
 *
 ****************************************************************************/

static int http_input(FAR struct http_server_s *server,
                      FAR struct http_conn_s *conn, FAR const char *data,
                      size_t len)
{
  FAR const char *end = data + len;
  enum webcommon_line_e type;
  int ret = 0;

  while (data < end && ret == 0)
    {
      if (conn->state == HTTP_STATE_SEND)
        {
          /* This is the next request, sent before the response to this one.
           * There is no place to keep it.  After the connection is closed,
           * the client sends it again.
           */

          conn->flags |= HTTP_CLOSE;
          break;
        }

      if (conn->state == HTTP_STATE_BODY)
        {
          len = MIN(conn->remaining, (uintmax_t)(end - data));
          conn->remaining -= len;
          ret = http_call(conn, conn->remaining > 0 ? HTTP_EVENT_MORE :
                          HTTP_EVENT_FINAL, data, len);
          data += len;
          continue;
        }

      if (conn->state <= HTTP_STATE_IDLE)
        {
          conn->state    = HTTP_STATE_REQUEST;
          conn->deadline = http_now() + HTTP_TIMEOUT;
        }

      type = webcommon_getline(&conn->line, &data, end);
      if (type == WEBCOMMON_LINE_NONE)
        {
          break;
        }
      else if (type == WEBCOMMON_LINE_LF)
        {
          ret = 400;
        }
      else if (conn->state == HTTP_STATE_HEADERS)
        {
          ret = conn->line.len == 0 ? http_begin(server, conn) :
                http_parse_header(server, conn,
                                  type == WEBCOMMON_LINE_TRUNC);
        }
      else if (type == WEBCOMMON_LINE_TRUNC)
        {
          ret = 414;
        }
      else if (conn->line.len > 0)
        {
          ret = http_parse_request(server, conn);
        }

      if (ret > 0)
        {
          /* Not all the headers were received, except with these */

          if (conn->line.len > 0 || type != WEBCOMMON_LINE_CRLF)
            {
              conn->flags |= HTTP_CLOSE;
            }

          ret = http_refuse(conn, ret);
        }
    }

  return ret;
}

/****************************************************************************
 * Name: http_output
 *
 * Description:
 *   Send the response, or a part of it.
 *
 ****************************************************************************/

static int http_output(FAR struct http_conn_s *conn)
{
  FAR struct http_out_s *out = conn->out;
  ssize_t ret;
  size_t len;
  size_t i;

  for (i = 0; i < nitems(conn->out) - 1 && out[i].len == 0; i++)
    {
    }

  len = out[i].len;
  if (len > 0)
    {
#ifdef HTTP_SENDWAITS
      len = MIN(len, HTTP_SENDSIZE);
#endif

      ret = send(conn->sd, out[i].data, len, MSG_NOSIGNAL);
      if (ret < 0)
        {
#ifndef HTTP_SENDWAITS
          if (errno == EAGAIN)
            {
              return 0;
            }
#endif

          return -errno;
        }

      out[i].data   += ret;
      out[i].len    -= ret;
      conn->deadline = http_now() + HTTP_TIMEOUT;
      if (out[i].len > 0 || i < nitems(conn->out) - 1)
        {
          return 0;
        }
    }

  if (conn->more)
    {
      return http_call(conn, HTTP_EVENT_FINAL, NULL, 0);
    }

  http_end(conn, HTTP_EVENT_COMPLETE);
  if ((conn->flags & HTTP_CLOSE) != 0)
    {
      return http_linger(conn);
    }

  http_reset(conn);
  return 0;
}

/****************************************************************************
 * Name: http_busytime
 *
 * Description:
 *   Get the time, in seconds, until a new client can take this connection:
 *   zero if it is free, or if its client does nothing.  A browser keeps
 *   connections open that it may never use again.
 *
 ****************************************************************************/

static time_t http_busytime(FAR struct http_conn_s *conn, time_t now)
{
  if (conn->sd < 0 || conn->state == HTTP_STATE_IDLE ||
      conn->state == HTTP_STATE_LINGER)
    {
      return 0;
    }

  if (conn->state == HTTP_STATE_NEW)
    {
      return MAX(conn->deadline - HTTP_TIMEOUT + HTTP_GRACE - now, 0);
    }

  return HTTP_TIMEOUT;
}

/****************************************************************************
 * Name: http_accept
 ****************************************************************************/

static void http_accept(FAR struct http_server_s *server)
{
  FAR struct http_conn_s *conn = NULL;
  time_t now = http_now();
  size_t i;
  int sd;

#ifdef HTTP_SENDWAITS
  static const struct timeval tv =
    {
      HTTP_TIMEOUT, 0
    };
#endif

  /* Get a free connection or, if there is none, the oldest that can be
   * taken.
   */

  for (i = 0; i < HTTP_NCONN; i++)
    {
      FAR struct http_conn_s *other = &server->conns[i];

      if (other->sd < 0)
        {
          conn = other;
          break;
        }

      if (http_busytime(other, now) == 0 &&
          (conn == NULL || other->deadline < conn->deadline))
        {
          conn = other;
        }
    }

  if (conn == NULL)
    {
      return;
    }

  sd = accept4(server->sd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
  if (sd < 0)
    {
      return;
    }

#ifdef HTTP_SENDWAITS
  setsockopt(sd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

  if (conn->sd >= 0)
    {
      http_close(conn);
    }

  conn->sd = sd;
  http_reset(conn);
  conn->state = HTTP_STATE_NEW;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: http_server_open
 ****************************************************************************/

int http_server_open(FAR const struct http_server_config_s *config,
                     FAR struct http_server_s **server)
{
  FAR struct http_server_s *priv;
  struct sockaddr_in addr;
  int optval = 1;
  int ret;
  size_t i;

  priv = calloc(1, sizeof(*priv));
  if (priv == NULL)
    {
      return -ENOMEM;
    }

  priv->config = config;
  for (i = 0; i < HTTP_NCONN; i++)
    {
      priv->conns[i].sd = -1;
    }

  priv->sd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (priv->sd < 0)
    {
      ret = -errno;
      free(priv);
      return ret;
    }

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons(config->port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);

  setsockopt(priv->sd, SOL_SOCKET, SO_REUSEADDR, &optval, sizeof(optval));

  /* The network resets the clients that do not fit in the backlog, and a
   * browser opens many connections at the same time.
   */

  if (bind(priv->sd, (FAR struct sockaddr *)&addr, sizeof(addr)) < 0 ||
      listen(priv->sd, SOMAXCONN) < 0)
    {
      ret = -errno;
      close(priv->sd);
      free(priv);
      return ret;
    }

  *server = priv;
  return 0;
}

/****************************************************************************
 * Name: http_server_port
 ****************************************************************************/

int http_server_port(FAR struct http_server_s *server)
{
  struct sockaddr_in addr;
  socklen_t len = sizeof(addr);

  if (getsockname(server->sd, (FAR struct sockaddr *)&addr, &len) < 0)
    {
      return -errno;
    }

  return ntohs(addr.sin_port);
}

/****************************************************************************
 * Name: http_server_poll
 ****************************************************************************/

int http_server_poll(FAR struct http_server_s *server, int timeout)
{
  FAR struct pollfd *fds = server->fds;
  FAR struct http_conn_s *conn;
  time_t now = http_now();
  time_t busy = HTTP_TIMEOUT;
  ssize_t len;
  size_t i;
  int wait;
  int ret;

  for (i = 0; i < HTTP_NCONN; i++)
    {
      conn = &server->conns[i];
      fds[i].fd     = conn->sd;
      fds[i].events = conn->state == HTTP_STATE_SEND ? POLLOUT : POLLIN;
      busy          = MIN(busy, http_busytime(conn, now));

      if (conn->sd >= 0)
        {
          /* The clock counts whole seconds: wait for the end of the last */

          wait = MAX(conn->deadline + 1 - now, 0) * 1000;
          if (timeout < 0 || wait < timeout)
            {
              timeout = wait;
            }
        }
    }

  /* With no place for them, new clients wait in the backlog */

  if (busy > 0 && (timeout < 0 || busy * 1000 < timeout))
    {
      timeout = busy * 1000;
    }

  fds[i].fd     = busy == 0 ? server->sd : -1;
  fds[i].events = POLLIN;

  if (poll(fds, HTTP_NCONN + 1, timeout) < 0)
    {
      return errno == EINTR ? 0 : -errno;
    }

  now = http_now();
  for (i = 0; i < HTTP_NCONN; i++)
    {
      conn = &server->conns[i];
      ret  = 0;
      if (conn->sd < 0)
        {
          continue;
        }

      if (now > conn->deadline)
        {
          ret = -ETIMEDOUT;
        }
      else if (fds[i].revents == 0)
        {
          continue;
        }
      else if (conn->state == HTTP_STATE_SEND)
        {
          ret = http_output(conn);
        }
      else
        {
          len = recv(conn->sd, server->rxbuf, sizeof(server->rxbuf), 0);
          if (len > 0)
            {
              if (conn->state == HTTP_STATE_BODY)
                {
                  conn->deadline = now + HTTP_TIMEOUT;
                }

              if (conn->state != HTTP_STATE_LINGER)
                {
                  ret = http_input(server, conn, server->rxbuf, len);
                }
            }
          else if (len == 0 || errno != EAGAIN)
            {
              ret = -ECONNRESET;
            }
        }

      if (ret < 0)
        {
          http_close(conn);
        }
    }

  if (fds[HTTP_NCONN].revents != 0)
    {
      http_accept(server);
    }

  return 0;
}

/****************************************************************************
 * Name: http_server_close
 ****************************************************************************/

void http_server_close(FAR struct http_server_s *server)
{
  size_t i;

  for (i = 0; i < HTTP_NCONN; i++)
    {
      if (server->conns[i].sd >= 0)
        {
          http_close(&server->conns[i]);
        }
    }

  close(server->sd);
  free(server);
}
