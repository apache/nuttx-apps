/****************************************************************************
 * apps/testing/nettest/http/test_server.c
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

#include <sys/mount.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>

#include "netutils/http_server.h"

#include "test_http.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_BUFSIZE    2048
#define TEST_MAXPOLLS   10000

#define HOST            "Host: a\r\n"
#define END             HOST "\r\n"
#define POST            "POST /echo HTTP/1.1\r\n"
#define CLOSED          "Connection: close\r\n"
#define TEXT            "Content-Type: text/plain\r\n"

#define TEST_CASE(...)  { __VA_ARGS__ }

/* The files are in a file system of their own */

#if defined(CONFIG_NETUTILS_HTTPSERVER_FS) && defined(CONFIG_FS_TMPFS)
#  define TEST_FILES
#endif

#define FS_MOUNT        "/test_http"
#define FS_DIR          FS_MOUNT "/www"

/* The request and the response of RFC 6455 section 1.3 */

#define WS_UPGRADE      "Upgrade: websocket\r\nConnection: Upgrade\r\n"
#define WS_KEY          "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
#define WS_VERSION      "Sec-WebSocket-Version: 13\r\n"
#define WS_ACCEPTED     "HTTP/1.1 101 \r\n" WS_UPGRADE \
                        "Sec-WebSocket-Accept: " \
                        "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n"
#define WS_GET(q)       "GET /ws" q " HTTP/1.1\r\n" WS_UPGRADE WS_VERSION \
                        WS_KEY END

/* Frames of the client, with no mask, and the ones that it must receive */

#define WS_CASE(i, o)   { i, o, sizeof(i) - 1, sizeof(o) - 1 }

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_case_s
{
  FAR const char *request;
  FAR const char *response;    /* NULL: only the status and the close */
  int status;
};

struct test_client_s
{
  int sd;
  FAR char *buffer;
  size_t size;
  size_t len;
  volatile bool done;
};

struct test_ws_s
{
  FAR const char *in;
  FAR const char *out;
  size_t inlen;
  size_t outlen;
};

struct test_echo_s
{
  char data[64];
  size_t len;
};

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

static int test_echo(FAR struct http_request_s *req, enum http_event_e event,
                     FAR struct http_response_s *resp);
static int test_stream(FAR struct http_request_s *req,
                       enum http_event_e event,
                       FAR struct http_response_s *resp);
static int test_refuse(FAR struct http_request_s *req,
                       enum http_event_e event,
                       FAR struct http_response_s *resp);

#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET
static int test_ws(FAR struct http_request_s *req, enum http_event_e event,
                   FAR struct http_response_s *resp);
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_page[] =
{
  'p', 'a', 'g', 'e'
};

static char g_large[20000];
static int g_events[6];

static const struct http_resource_s g_resources[] =
{
  HTTP_STATIC("/", g_page, "text/html", NULL),
  HTTP_STATIC("/a b.js", g_page, "text/javascript", "gzip"),
  HTTP_STATIC("/large", g_large, NULL, NULL),
  HTTP_DYNAMIC("/echo", HTTP_POST | HTTP_PUT, test_echo, NULL),
  HTTP_DYNAMIC("/stream", HTTP_GET, test_stream, "part "),
  HTTP_DYNAMIC("/refuse/*", HTTP_GET | HTTP_POST, test_refuse, NULL),
#ifdef TEST_FILES
  HTTP_FS("/files/*", FS_DIR),
#endif
#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET
  HTTP_WEBSOCKET("/ws", test_ws, NULL),
#endif
};

static const struct http_server_config_s g_config =
{
  .resources  = g_resources,
  .nresources = nitems(g_resources),
};

static const struct test_case_s g_cases[] =
{
  /* Constant data */

  TEST_CASE("GET / HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Type: text/html\r\n"
            "Content-Length: 4\r\n\r\npage", 200),
  TEST_CASE("HEAD / HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Type: text/html\r\n"
            "Content-Length: 4\r\n\r\n", 200),
  TEST_CASE("GET /a%20b.js?c=%20 HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Type: text/javascript\r\n"
            "Content-Encoding: gzip\r\nContent-Length: 4\r\n\r\npage", 200),
  TEST_CASE("GET http://a:80/ HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Type: text/html\r\n"
            "Content-Length: 4\r\n\r\npage", 200),
  TEST_CASE("\r\nGET / HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Type: text/html\r\n"
            "Content-Length: 4\r\n\r\npage", 200),
  TEST_CASE("GET / HTTP/1.1\r\n" CLOSED END,
            "HTTP/1.1 200 \r\nContent-Type: text/html\r\n" CLOSED
            "Content-Length: 4\r\n\r\npage", 200),
  TEST_CASE("GET / HTTP/1.0\r\n\r\n",
            "HTTP/1.1 200 \r\nContent-Type: text/html\r\n" CLOSED
            "Content-Length: 4\r\n\r\npage", 200),

  /* Callbacks */

  TEST_CASE(POST HOST "Content-Length: 11\r\n\r\nhello\r\nbody",
            "HTTP/1.1 201 \r\nX-Test: 1\r\nContent-Length: 11\r\n\r\n"
            "hello\r\nbody", 201),
  TEST_CASE(POST HOST "content-length:0\r\n\r\n",
            "HTTP/1.1 201 \r\nX-Test: 1\r\nContent-Length: 0\r\n\r\n", 201),
  TEST_CASE("GET /stream?3 HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nTransfer-Encoding: chunked\r\n\r\n"
            "6\r\npart 0\r\n6\r\npart 1\r\n6\r\npart 2\r\n0\r\n\r\n", 200),
  TEST_CASE("GET /stream?1 HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Length: 6\r\n\r\npart 0", 200),
  TEST_CASE("GET /stream?0 HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nContent-Length: 0\r\n\r\n", 200),
  TEST_CASE("GET /stream?2e HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nTransfer-Encoding: chunked\r\n\r\n"
            "6\r\npart 0\r\n6\r\npart 1\r\n0\r\n\r\n", 200),
  TEST_CASE("GET /stream?3 HTTP/1.0\r\n\r\n",
            "HTTP/1.1 200 \r\n" CLOSED "\r\npart 0part 1part 2", 200),
  TEST_CASE("HEAD /stream?3 HTTP/1.1\r\n" END,
            "HTTP/1.1 200 \r\nTransfer-Encoding: chunked\r\n\r\n", 200),

  /* Errors that keep the connection */

  TEST_CASE("GET /none HTTP/1.1\r\n" END,
            "HTTP/1.1 404 \r\n" TEXT
            "Content-Length: 15\r\n\r\nHTTP error 404\n", 404),
  TEST_CASE("GET /echo HTTP/1.1\r\n" END,
            "HTTP/1.1 405 \r\n" TEXT "Allow: POST, PUT\r\n"
            "Content-Length: 15\r\n\r\nHTTP error 405\n", 405),
  TEST_CASE("GET /refuse/403 HTTP/1.1\r\n" END,
            "HTTP/1.1 403 \r\n" TEXT
            "Content-Length: 15\r\n\r\nHTTP error 403\n", 403),
  TEST_CASE("GET /refuse/ HTTP/1.1\r\n" END,
            "HTTP/1.1 500 \r\n" TEXT
            "Content-Length: 15\r\n\r\nHTTP error 500\n", 500),

  /* Errors that close it */

  TEST_CASE("GET /\r\n\r\n", NULL, 400),
  TEST_CASE("GET\r\n\r\n", NULL, 400),
  TEST_CASE("GET / FTP/1.1\r\n\r\n", NULL, 400),
  TEST_CASE("GET / HTTP/2.0\r\n\r\n", NULL, 505),
  TEST_CASE("BREW / HTTP/1.1\r\n" END, NULL, 501),
  TEST_CASE("GET page HTTP/1.1\r\n" END, NULL, 400),
  TEST_CASE("GET /%00 HTTP/1.1\r\n" END, NULL, 400),
  TEST_CASE("GET /%4 HTTP/1.1\r\n" END, NULL, 400),
  TEST_CASE("GET /%zz HTTP/1.1\r\n" END, NULL, 400),
  TEST_CASE("GET / HTTP/1.1\n" END, NULL, 400),
  TEST_CASE("GET / HTTP/1.1\r\n" HOST "\n", NULL, 400),
  TEST_CASE("GET / HTTP/1.1\r\n" HOST END, NULL, 400),
  TEST_CASE("GET / HTTP/1.1\r\nName : x\r\n" END, NULL, 400),
  TEST_CASE("GET / HTTP/1.1\r\n" HOST " folded\r\n\r\n", NULL, 400),
  TEST_CASE("GET / HTTP/1.1\r\nNoColon\r\n" END, NULL, 400),
  TEST_CASE(POST "Content-Length: -1\r\n" END, NULL, 400),
  TEST_CASE(POST "Content-Length: 1 1\r\n" END, NULL, 400),
  TEST_CASE(POST "Content-Length: 99999999999999999999\r\n" END, NULL, 400),
  TEST_CASE(POST "Content-Length: 1\r\nContent-Length: 1\r\n" END "x",
            NULL, 400),
  TEST_CASE(POST "Content-Length: 1\r\nTransfer-Encoding: chunked\r\n" END
            "1\r\nx\r\n0\r\n\r\n", NULL, 501),
  TEST_CASE("GET / HTTP/1.1\r\nContent-Length: 1\r\n" END "x", NULL, 413),
  TEST_CASE("POST /none HTTP/1.1\r\nContent-Length: 1\r\n" END "x", NULL,
            404),
  TEST_CASE("POST /refuse/413 HTTP/1.1\r\nContent-Length: 9\r\n" END
            "123456789", NULL, 413),
};

#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET
static int g_pipe[2];
static size_t g_received;

/* Requests that open no WebSocket */

static const struct test_case_s g_ws_errors[] =
{
  TEST_CASE("GET /ws HTTP/1.1\r\n" END,
            "HTTP/1.1 426 \r\n" TEXT WS_UPGRADE WS_VERSION
            "Content-Length: 15\r\n\r\nHTTP error 426\n", 426),
  TEST_CASE("GET /ws HTTP/1.1\r\n" WS_UPGRADE WS_KEY
            "Sec-WebSocket-Version: 8\r\n" END,
            "HTTP/1.1 426 \r\n" TEXT WS_UPGRADE WS_VERSION
            "Content-Length: 15\r\n\r\nHTTP error 426\n", 426),
  TEST_CASE("GET /ws HTTP/1.1\r\n" WS_UPGRADE WS_VERSION END,
            "HTTP/1.1 400 \r\n" TEXT
            "Content-Length: 15\r\n\r\nHTTP error 400\n", 400),
  TEST_CASE("GET /ws?503 HTTP/1.1\r\n" WS_UPGRADE WS_VERSION WS_KEY END,
            "HTTP/1.1 503 \r\n" TEXT
            "Content-Length: 15\r\n\r\nHTTP error 503\n", 503),
  TEST_CASE("GET /ws HTTP/1.0\r\n" WS_UPGRADE WS_VERSION WS_KEY END,
            NULL, 426),
  TEST_CASE("GET /ws HTTP/1.1\r\n" WS_KEY WS_KEY END, NULL, 400),
  TEST_CASE("GET /ws HTTP/1.1\r\nSec-WebSocket-Key: short\r\n" END, NULL,
            400),
  TEST_CASE("GET /ws HTTP/1.1\r\nOrigin: http://b\r\n" END, NULL, 403),
  TEST_CASE("GET /ws HTTP/1.1\r\n" HOST "Origin: http://ab\r\n\r\n", NULL,
            403),
  TEST_CASE("GET /ws HTTP/1.1\r\n" HOST "Origin: null\r\n\r\n", NULL,
            403),
};

static const struct test_ws_s g_ws_cases[] =
{
  /* Messages, which the handler sends back */

  WS_CASE("\x81\x05" "hello", "\x81\x05" "hello"),
  WS_CASE("\x82\x05" "\0\1\2\3\4", "\x82\x05" "\0\1\2\3\4"),
  WS_CASE("\x81\x01" "a" "\x81\x01" "b" "\x82\x01" "c",
          "\x81\x01" "a" "\x81\x01" "b" "\x82\x01" "c"),
  WS_CASE("\x81\x00" "\x81\x01" "a", "\x81\x01" "a"),

  /* A message in many frames, some of them empty, and others in between */

  WS_CASE("\x01\x02" "he" "\x89\x02" "hi" "\x00\x00" "\x00\x02" "ll"
          "\x8a\x00" "\x80\x01" "o",
          "\x8a\x02" "hi" "\x81\x05" "hello"),
  WS_CASE("\x02\x00" "\x00\x01" "a" "\x80\x00", "\x82\x01" "a"),
  WS_CASE("\x89\x00" "\x89\x01" "a", "\x8a\x00" "\x8a\x01" "a"),

  /* The client closes */

  WS_CASE("\x88\x00", "\x88\x00"),
  WS_CASE("\x88\x05" "\x03\xe9" "bye", "\x88\x02" "\x03\xe9"),

  /* The handler closes */

  WS_CASE("\x81\x04" "1000", "\x88\x02" "\x03\xe8"),
  WS_CASE("\x81\x04" "4001", "\x88\x02" "\x0f\xa1"),
  WS_CASE("\x81\x02" "-5", "\x88\x02" "\x03\xf3"),

  /* Errors of the client */

  WS_CASE("\xc1\x01" "a", "\x88\x02" "\x03\xea"),
  WS_CASE("\x83\x01" "a", "\x88\x02" "\x03\xea"),
  WS_CASE("\x80\x01" "a", "\x88\x02" "\x03\xea"),
  WS_CASE("\x01\x01" "a" "\x81\x01" "b", "\x88\x02" "\x03\xea"),
  WS_CASE("\x8b\x00", "\x88\x02" "\x03\xea"),
  WS_CASE("\x09\x01" "a", "\x88\x02" "\x03\xea"),
  WS_CASE("\x88\x01" "a", "\x88\x02" "\x03\xea"),
  WS_CASE("\x88\x02" "\0\1", "\x88\x02" "\x03\xea"),
};
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_echo
 *
 * Description:
 *   Return the body of the request.
 *
 ****************************************************************************/

static int test_echo(FAR struct http_request_s *req, enum http_event_e event,
                     FAR struct http_response_s *resp)
{
  FAR struct test_echo_s *echo = req->priv;

  g_events[event]++;
  if (echo == NULL)
    {
      echo = req->priv = calloc(1, sizeof(*echo));
      assert_non_null(echo);
    }

  switch (event)
    {
      case HTTP_EVENT_MORE:
      case HTTP_EVENT_FINAL:
        assert_true(echo->len + req->len <= sizeof(echo->data));
        memcpy(&echo->data[echo->len], req->data, req->len);
        echo->len    += req->len;
        resp->status  = 201;
        resp->headers = "X-Test: 1\r\n";
        resp->body    = echo->data;
        resp->len     = echo->len;
        break;

      default:
        free(echo);
        break;
    }

  return 0;
}

/****************************************************************************
 * Name: test_stream
 *
 * Description:
 *   Return as many parts as the query says.  With an 'e', another part, an
 *   empty one, is the end.
 *
 ****************************************************************************/

static int test_stream(FAR struct http_request_s *req,
                       enum http_event_e event,
                       FAR struct http_response_s *resp)
{
  intptr_t n = (intptr_t)req->priv;
  int count = atoi(req->query);

  g_events[event]++;
  if (event == HTTP_EVENT_FINAL && n < count)
    {
      resp->len  = snprintf(resp->buffer, resp->buflen, "%s%d",
                            (FAR const char *)req->arg, (int)n);
      resp->body = resp->buffer;
      req->priv  = (FAR void *)++n;
      resp->more = n < count || strchr(req->query, 'e') != NULL;
    }

  return 0;
}

/****************************************************************************
 * Name: test_refuse
 ****************************************************************************/

static int test_refuse(FAR struct http_request_s *req,
                       enum http_event_e event,
                       FAR struct http_response_s *resp)
{
  int status = atoi(req->name);

  g_events[event]++;
  return status != 0 ? status : -EIO;
}

#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET

/****************************************************************************
 * Name: test_ws
 *
 * Description:
 *   Return each message, or close with the code that is in it.  The query
 *   selects other things to do.
 *
 ****************************************************************************/

static int test_ws(FAR struct http_request_s *req, enum http_event_e event,
                   FAR struct http_response_s *resp)
{
  FAR struct test_echo_s *echo = req->priv;
  ssize_t ret;

  g_events[event]++;
  if (event == HTTP_EVENT_OPEN)
    {
      assert_int_equal(req->fd, -1);
      if (*req->query != '\0' && atoi(req->query) != 0)
        {
          return atoi(req->query);
        }

      req->priv = calloc(1, sizeof(*echo));
      assert_non_null(req->priv);
      req->fd    = strcmp(req->query, "pipe") == 0 ? g_pipe[0] : -1;
      resp->more = strcmp(req->query, "more") == 0 ||
                   strcmp(req->query, "endless") == 0 ||
                   strcmp(req->query, "large") == 0;
      return 0;
    }

  /* A request that was refused has no memory */

  if (event == HTTP_EVENT_COMPLETE || event == HTTP_EVENT_ABORTED)
    {
      free(echo);
      return 0;
    }

  if (req->fd >= 0 && event == HTTP_EVENT_READY)
    {
      ret = read(req->fd, resp->buffer, resp->buflen);
      if (ret <= 0)
        {
          return 1000;
        }

      resp->body = resp->buffer;
      resp->len  = ret;
      return 0;
    }

  if (event == HTTP_EVENT_READY)
    {
      if (strcmp(req->query, "large") == 0)
        {
          resp->body = g_large;
          resp->len  = sizeof(g_large);
          return 0;
        }

      resp->text = true;
      resp->body = resp->buffer;
      resp->len  = snprintf(resp->buffer, resp->buflen, "%zu", echo->len);
      resp->more = ++echo->len < 3 || strcmp(req->query, "endless") == 0;
      return 0;
    }

  g_received += req->len;
  if (strcmp(req->query, "count") == 0)
    {
      return 0;
    }

  assert_true(echo->len + req->len < sizeof(echo->data));
  memcpy(&echo->data[echo->len], req->data, req->len);
  echo->len += req->len;
  if (event == HTTP_EVENT_FINAL)
    {
      echo->data[echo->len] = '\0';
      if (req->text && atoi(echo->data) != 0)
        {
          return atoi(echo->data);
        }

      resp->text = req->text;
      resp->body = echo->data;
      resp->len  = echo->len;
      echo->len  = 0;
    }

  return 0;
}

/****************************************************************************
 * Name: test_ws_mask
 *
 * Description:
 *   Convert frames of a server into frames of a client.
 *
 ****************************************************************************/

static size_t test_ws_mask(FAR char *dest, FAR const char *src, size_t len)
{
  static const char mask[] =
    {
      0x12, 0x34, 0x56, 0x78
    };

  FAR const char *end = src + len;
  FAR char *start = dest;
  size_t n;
  size_t i;

  while (src < end)
    {
      n = src[1];
      *dest++ = *src++;
      *dest++ = *src++ | 0x80;
      memcpy(dest, mask, sizeof(mask));
      dest += sizeof(mask);
      for (i = 0; i < n; i++)
        {
          *dest++ = *src++ ^ mask[i % sizeof(mask)];
        }
    }

  return dest - start;
}

#endif /* CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET */

/****************************************************************************
 * Name: test_header
 ****************************************************************************/

static int test_header(FAR struct http_request_s *req,
                       FAR const char *header)
{
  if (header == NULL)
    {
      return req->priv != NULL ? 0 :
             strcmp(req->path, "/none") == 0 ? 405 : 401;
    }

  if (strcmp(header, "Authorization: Basic YTpi") == 0)
    {
      req->priv = req;
    }

  return 0;
}

/****************************************************************************
 * Name: test_connect
 ****************************************************************************/

static int test_connect(FAR struct http_server_s *server)
{
  struct sockaddr_in addr;
  int sd;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons(http_server_port(server));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_true(sd >= 0);
  assert_int_equal(connect(sd, (FAR struct sockaddr *)&addr, sizeof(addr)),
                   0);
  assert_int_equal(http_server_poll(server, 1000), 0);
  return sd;
}

/****************************************************************************
 * Name: test_send
 ****************************************************************************/

static void test_send(FAR struct http_server_s *server, int sd,
                      FAR const char *data, size_t len, size_t piece)
{
  size_t n;

  while (len > 0)
    {
      /* The server can close the connection before the end */

      n = MIN(len, piece);
      if (send(sd, data, n, MSG_NOSIGNAL) != n)
        {
          break;
        }

      data += n;
      len  -= n;
      assert_int_equal(http_server_poll(server, 0), 0);
    }
}

/****************************************************************************
 * Name: test_recv
 *
 * Description:
 *   Receive a response of a known length, or up to the end if len is 0.
 *
 * Returned Value:
 *   The length of what was received.  *closed tells if that is all.
 *
 ****************************************************************************/

static size_t test_recv(FAR struct http_server_s *server, int sd,
                        FAR char *buffer, size_t size, size_t len,
                        FAR bool *closed)
{
  size_t total = 0;
  ssize_t ret;
  int i;

  *closed = false;
  for (i = 0; i < TEST_MAXPOLLS && (len == 0 || total < len); i++)
    {
      assert_int_equal(http_server_poll(server, 1), 0);
      ret = recv(sd, &buffer[total], size - 1 - total, MSG_DONTWAIT);
      if (ret == 0)
        {
          *closed = true;
          break;
        }

      if (ret > 0)
        {
          total += ret;
        }
      else
        {
          assert_int_equal(errno, EAGAIN);
        }
    }

  assert_true(i < TEST_MAXPOLLS);
  buffer[total] = '\0';
  return total;
}

#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET

/****************************************************************************
 * Name: test_ws_connect
 ****************************************************************************/

static int test_ws_connect(FAR struct http_server_s *server,
                           FAR const char *request)
{
  char buffer[TEST_BUFSIZE];
  bool closed;
  int sd = test_connect(server);

  test_send(server, sd, request, strlen(request), TEST_BUFSIZE);
  test_recv(server, sd, buffer, sizeof(buffer), sizeof(WS_ACCEPTED) - 1,
            &closed);
  assert_string_equal(buffer, WS_ACCEPTED);
  return sd;
}

/****************************************************************************
 * Name: test_ws_ended
 *
 * Description:
 *   Wait for the last event of a WebSocket, which must come only once.
 *
 ****************************************************************************/

static void test_ws_ended(FAR struct http_server_s *server)
{
  int i;

  for (i = 0; i < 100 && g_events[HTTP_EVENT_COMPLETE] +
       g_events[HTTP_EVENT_ABORTED] == 0; i++)
    {
      http_server_poll(server, 10);
    }

  http_server_poll(server, 0);
  assert_int_equal(g_events[HTTP_EVENT_COMPLETE] +
                   g_events[HTTP_EVENT_ABORTED], 1);
}

#endif /* CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET */

/****************************************************************************
 * Name: test_client_thread
 *
 * Description:
 *   Receive up to the end.  It is a thread because, without write buffers,
 *   the server waits for the client.
 *
 ****************************************************************************/

static FAR void *test_client_thread(FAR void *arg)
{
  FAR struct test_client_s *client = arg;
  ssize_t ret;

  do
    {
      ret = recv(client->sd, &client->buffer[client->len],
                 client->size - client->len, 0);
      client->len += MAX(ret, 0);
    }
  while (ret > 0 && client->len < client->size);

  client->done = true;
  return NULL;
}

/****************************************************************************
 * Name: test_request
 *
 * Description:
 *   Send a request, and compare the whole response.
 *
 ****************************************************************************/

static void test_request(FAR struct http_server_s *server, int sd,
                         FAR const struct test_case_s *test, size_t piece)
{
  char expected[20];
  char buffer[TEST_BUFSIZE];
  bool closed;

  memset(g_events, 0, sizeof(g_events));
  test_send(server, sd, test->request, strlen(test->request), piece);
  test_recv(server, sd, buffer, sizeof(buffer),
            test->response != NULL ? strlen(test->response) : 0, &closed);

  if (test->response != NULL)
    {
      assert_string_equal(buffer, test->response);
    }
  else
    {
      snprintf(expected, sizeof(expected), "HTTP/1.1 %d \r\n",
               test->status);
      if (strncmp(buffer, expected, strlen(expected)) != 0)
        {
          print_message("piece %zu: %s\n%s\n", piece, test->request, buffer);
        }

      assert_memory_equal(buffer, expected, strlen(expected));
      assert_non_null(strstr(buffer, CLOSED));
      assert_true(closed);
    }

  /* The handler always gets one last event */

  http_server_poll(server, 0);
  assert_int_equal(g_events[HTTP_EVENT_COMPLETE] +
                   g_events[HTTP_EVENT_ABORTED],
                   (g_events[HTTP_EVENT_MORE] +
                    g_events[HTTP_EVENT_FINAL] +
                    g_events[HTTP_EVENT_OPEN]) > 0);
}

#ifdef TEST_FILES

/****************************************************************************
 * Name: test_write
 ****************************************************************************/

static void test_write(FAR const char *path, FAR const void *data,
                       size_t len)
{
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);

  assert_true(fd >= 0);
  assert_int_equal(write(fd, data, len), len);
  assert_int_equal(close(fd), 0);
}

/****************************************************************************
 * Name: test_mount
 ****************************************************************************/

static void test_mount(void)
{
  assert_int_equal(mount(NULL, FS_MOUNT, "tmpfs", 0, NULL), 0);
  assert_int_equal(mkdir(FS_DIR, 0777), 0);
}

#endif /* TEST_FILES */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_server_requests
 *
 * Description:
 *   Each request in a connection of its own, cut in pieces.
 *
 ****************************************************************************/

void test_server_requests(FAR void **state)
{
  static const size_t pieces[] =
    {
      TEST_BUFSIZE, 1, 7
    };

  FAR struct http_server_s *server;
  size_t i;
  size_t j;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  for (i = 0; i < nitems(g_cases); i++)
    {
      for (j = 0; j < nitems(pieces); j++)
        {
          sd = test_connect(server);
          test_request(server, sd, &g_cases[i], pieces[j]);
          close(sd);
        }
    }

  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_keepalive
 *
 * Description:
 *   Many requests in one connection.
 *
 ****************************************************************************/

void test_server_keepalive(FAR void **state)
{
  FAR struct http_server_s *server;
  size_t i;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  sd = test_connect(server);
  for (i = 0; i < 2 * nitems(g_cases); i++)
    {
      FAR const struct test_case_s *test = &g_cases[i % nitems(g_cases)];

      if (test->response != NULL && strstr(test->response, CLOSED) == NULL)
        {
          test_request(server, sd, test, TEST_BUFSIZE);
        }
    }

  close(sd);
  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_longline
 *
 * Description:
 *   An URL and a header longer than the buffer.
 *
 ****************************************************************************/

void test_server_longline(FAR void **state)
{
  static const char * const starts[] =
    {
      "GET /", "GET / HTTP/1.1\r\nCookie: ",
      "POST /echo HTTP/1.1\r\nContent-Length: "
    };

  static const char * const ends[] =
    {
      " HTTP/1.1\r\n" END, "\r\n" END, "\r\n" END
    };

  static const int status[] =
    {
      414, 200, 400
    };

  FAR struct http_server_s *server;
  char request[CONFIG_NETUTILS_HTTPSERVER_BUFSIZE + 128];
  char buffer[TEST_BUFSIZE];
  bool closed;
  size_t len;
  size_t i;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  for (i = 0; i < nitems(starts); i++)
    {
      strlcpy(request, starts[i], sizeof(request));
      len = strlen(request);
      memset(&request[len], '1', CONFIG_NETUTILS_HTTPSERVER_BUFSIZE);
      len += CONFIG_NETUTILS_HTTPSERVER_BUFSIZE;
      strlcpy(&request[len], ends[i], sizeof(request) - len);

      sd = test_connect(server);
      test_send(server, sd, request, strlen(request), 100);
      test_recv(server, sd, buffer, sizeof(buffer), 13, &closed);
      assert_int_equal(atoi(&buffer[9]), status[i]);
      close(sd);
    }

  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_clients
 *
 * Description:
 *   Clients that stop in the middle do not block the other ones, and a
 *   client that waits for nothing gives its place to a new one.
 *
 ****************************************************************************/

void test_server_clients(FAR void **state)
{
  static const char part[] = POST "Content-Length: 9\r\n" END "abc";

  FAR struct http_server_s *server;
  char buffer[TEST_BUFSIZE];
  bool closed;
  int sds[CONFIG_NETUTILS_HTTPSERVER_NCONN];
  size_t i;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);

  /* All but one stop in the body.  The last one has its response, and does
   * nothing more.
   */

  for (i = 0; i < nitems(sds); i++)
    {
      sds[i] = test_connect(server);
      if (i < nitems(sds) - 1)
        {
          test_send(server, sds[i], part, sizeof(part) - 1, 20);
        }
      else
        {
          test_request(server, sds[i], &g_cases[0], TEST_BUFSIZE);
        }
    }

  /* The new one takes the place of the idle one */

  sd = test_connect(server);
  test_request(server, sd, &g_cases[0], TEST_BUFSIZE);
  test_recv(server, sds[nitems(sds) - 1], buffer, sizeof(buffer), 0,
            &closed);
  assert_true(closed);

  /* A client that disappears.  With one connection, there is none left. */

  memset(g_events, 0, sizeof(g_events));
  close(sds[0]);
  for (i = 0; i < 100 && g_events[HTTP_EVENT_ABORTED] == 0; i++)
    {
      http_server_poll(server, 10);
    }

  assert_int_equal(g_events[HTTP_EVENT_ABORTED], nitems(sds) > 1 ? 1 : 0);

  /* The server stops with requests in progress */

  http_server_close(server);
  assert_int_equal(g_events[HTTP_EVENT_ABORTED], nitems(sds) - 1);

  close(sd);
  for (i = 1; i < nitems(sds); i++)
    {
      close(sds[i]);
    }
}

/****************************************************************************
 * Name: test_server_burst
 *
 * Description:
 *   More clients than the server has connections, all at the same time.  A
 *   request that is still on its way must not be lost, and the clients that
 *   send nothing must not keep the others out.
 *
 ****************************************************************************/

void test_server_burst(FAR void **state)
{
  FAR struct http_server_s *server;
  int sds[CONFIG_NETUTILS_HTTPSERVER_NCONN + 1];
  size_t i;

  assert_int_equal(http_server_open(&g_config, &server), 0);

  for (i = 0; i < nitems(sds); i++)
    {
      sds[i] = test_connect(server);
    }

  test_request(server, sds[0], &g_cases[0], TEST_BUFSIZE);
  test_request(server, sds[nitems(sds) - 1], &g_cases[0], TEST_BUFSIZE);

  http_server_close(server);
  for (i = 0; i < nitems(sds); i++)
    {
      close(sds[i]);
    }
}

/****************************************************************************
 * Name: test_server_large
 ****************************************************************************/

void test_server_large(FAR void **state)
{
  static const char request[] = "GET /large HTTP/1.1\r\n" CLOSED END;

  FAR struct http_server_s *server;
  struct test_client_s client;
  pthread_t thread;
  FAR char *body;
  size_t i;

  for (i = 0; i < sizeof(g_large); i++)
    {
      g_large[i] = i * 7 + (i >> 8);
    }

  memset(&client, 0, sizeof(client));
  client.size   = sizeof(g_large) + TEST_BUFSIZE;
  client.buffer = malloc(client.size);
  assert_non_null(client.buffer);

  assert_int_equal(http_server_open(&g_config, &server), 0);
  client.sd = test_connect(server);
  test_send(server, client.sd, request, sizeof(request) - 1, TEST_BUFSIZE);
  assert_int_equal(pthread_create(&thread, NULL, test_client_thread,
                                  &client), 0);
  for (i = 0; i < TEST_MAXPOLLS && !client.done; i++)
    {
      assert_int_equal(http_server_poll(server, 10), 0);
    }

  close(client.sd);
  http_server_close(server);
  pthread_join(thread, NULL);

  body = memmem(client.buffer, client.len, "\r\n\r\n", 4);
  assert_non_null(body);
  body += 4;
  assert_int_equal(&client.buffer[client.len] - body, sizeof(g_large));
  assert_memory_equal(body, g_large, sizeof(g_large));
  free(client.buffer);
}

/****************************************************************************
 * Name: test_server_header
 *
 * Description:
 *   The callback for the headers can refuse a request.
 *
 ****************************************************************************/

void test_server_header(FAR void **state)
{
  static const struct test_case_s tests[] =
    {
      TEST_CASE("GET /stream?0 HTTP/1.1\r\n" END,
                "HTTP/1.1 401 \r\n" TEXT
                "WWW-Authenticate: Basic realm=\"NuttX\"\r\n"
                "Content-Length: 15\r\n\r\nHTTP error 401\n", 401),
      TEST_CASE("GET / HTTP/1.1\r\nAuthorization: Basic YTpi\r\n" END,
                "HTTP/1.1 200 \r\nContent-Type: text/html\r\n"
                "Content-Length: 4\r\n\r\npage", 200),
      TEST_CASE("GET /none HTTP/1.1\r\n" END,
                "HTTP/1.1 405 \r\n" TEXT
                "Content-Length: 15\r\n\r\nHTTP error 405\n", 405),
    };

  struct http_server_config_s config = g_config;
  FAR struct http_server_s *server;
  int sd;

  config.header = test_header;
  assert_int_equal(http_server_open(&config, &server), 0);
  sd = test_connect(server);
  test_request(server, sd, &tests[0], TEST_BUFSIZE);
  test_request(server, sd, &tests[1], TEST_BUFSIZE);
  test_request(server, sd, &tests[2], TEST_BUFSIZE);
  close(sd);
  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_timeout
 *
 * Description:
 *   A client that sends its headers too slowly.
 *
 ****************************************************************************/

void test_server_timeout(FAR void **state)
{
  static const char request[] = "GET / HTTP/1.1\r\n" HOST "X:";

  FAR struct http_server_s *server;
  struct timespec start;
  struct timespec now;
  char buffer[TEST_BUFSIZE];
  long elapsed;
  int sd;
  int i;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  clock_gettime(CLOCK_MONOTONIC, &start);
  sd = test_connect(server);
  for (i = 0; i < 20 * CONFIG_NETUTILS_HTTPSERVER_TIMEOUT; i++)
    {
      if (send(sd, &request[MIN(i, 25)], 1, MSG_NOSIGNAL) != 1 ||
          recv(sd, buffer, sizeof(buffer), MSG_DONTWAIT) == 0)
        {
          break;
        }

      usleep(100000);
      http_server_poll(server, 0);
    }

  clock_gettime(CLOCK_MONOTONIC, &now);
  elapsed = (now.tv_sec - start.tv_sec) * 1000 +
            (now.tv_nsec - start.tv_nsec) / 1000000;

  /* Never before the timeout, and no more than about a second after it */

  assert_true(elapsed >= CONFIG_NETUTILS_HTTPSERVER_TIMEOUT * 1000);
  assert_true(elapsed < (CONFIG_NETUTILS_HTTPSERVER_TIMEOUT + 2) * 1000);
  close(sd);
  http_server_close(server);
}

#ifdef TEST_FILES

/****************************************************************************
 * Name: test_server_files
 *
 * Description:
 *   The files of a directory, and nothing out of it.
 *
 ****************************************************************************/

void test_server_files(FAR void **state)
{
#define FILE_GET(p) "GET /files/" p " HTTP/1.1\r\n" END
#define FILE_404(p) \
    TEST_CASE("GET /files/" p " HTTP/1.1\r\n" CLOSED END, NULL, 404)
#define FILE_OK(t, l, d) \
    "HTTP/1.1 200 \r\nContent-Type: " t "\r\nContent-Length: " l \
    "\r\n\r\n" d

  static const struct test_case_s cases[] =
    {
      TEST_CASE(FILE_GET("a.txt"), FILE_OK("text/plain", "5", "hello")),
      FILE_404("%61.TXT?q"),
      TEST_CASE(FILE_GET(""), FILE_OK("text/html", "4", "page")),
      FILE_404("sub/"),
      TEST_CASE(FILE_GET("sub/b"),
                FILE_OK("application/octet-stream", "1", "b")),
      TEST_CASE(FILE_GET("..c"),
                FILE_OK("application/octet-stream", "1", "c")),
      TEST_CASE(FILE_GET("empty.PNG"), FILE_OK("image/png", "0", "")),
      TEST_CASE("HEAD /files/large.js HTTP/1.1\r\n" END,
                FILE_OK("text/javascript", "20000", "")),

      FILE_404("none"),
      FILE_404("sub"),
      FILE_404(".."),
      FILE_404("../secret"),
      FILE_404("%2e%2E/secret"),
      FILE_404("..%2fsecret"),
      FILE_404("%2e%2e%2Fsecret"),
      FILE_404("sub/../../secret"),
      FILE_404("/../secret"),
      FILE_404("sub/.."),
      FILE_404("/test_http/secret"),
      TEST_CASE("POST /files/a.txt HTTP/1.1\r\n" CLOSED END, NULL, 405),
      TEST_CASE("GET /files/a.txt HTTP/1.1\r\nContent-Length: 1\r\n" END
                "x", NULL, 413),
    };

  FAR struct http_server_s *server;
  char request[CONFIG_NETUTILS_HTTPSERVER_BUFSIZE];
  char buffer[TEST_BUFSIZE];
  bool closed;
  size_t i;
  int sd;

  test_mount();
  assert_int_equal(mkdir(FS_DIR "/sub", 0777), 0);
  test_write(FS_MOUNT "/secret", "secret", 6);
  test_write(FS_DIR "/a.txt", "hello", 5);
  test_write(FS_DIR "/index.html", "page", 4);
  test_write(FS_DIR "/sub/b", "b", 1);
  test_write(FS_DIR "/..c", "c", 1);
  test_write(FS_DIR "/empty.PNG", "", 0);
  test_write(FS_DIR "/large.js", g_large, sizeof(g_large));

  assert_int_equal(http_server_open(&g_config, &server), 0);
  for (i = 0; i < nitems(cases); i++)
    {
      sd = test_connect(server);
      test_request(server, sd, &cases[i], TEST_BUFSIZE);
      close(sd);
    }

  /* All of them in one connection */

  sd = test_connect(server);
  for (i = 0; i < nitems(cases); i++)
    {
      if (cases[i].response != NULL)
        {
          test_request(server, sd, &cases[i], TEST_BUFSIZE);
        }
    }

  close(sd);

  /* The longest URL, with no place for the directory before it */

  strlcpy(request, "GET /files/", sizeof(request));
  memset(&request[11], 'a', sizeof(request) - 11);
  strlcpy(&request[4 + CONFIG_NETUTILS_HTTPSERVER_BUFSIZE - 192 - 64 - 2],
          " HTTP/1.1\r\n" END, 100);
  sd = test_connect(server);
  test_send(server, sd, request, strlen(request), TEST_BUFSIZE);
  test_recv(server, sd, buffer, sizeof(buffer), 13, &closed);
  assert_int_equal(atoi(&buffer[9]), 414);
  close(sd);

  http_server_close(server);
  assert_int_equal(umount(FS_MOUNT), 0);
}

/****************************************************************************
 * Name: test_server_file_changes
 *
 * Description:
 *   A large file that stays the same, grows or gets shorter while it is
 *   sent, and a client that closes in the middle.  The file is always
 *   closed.
 *
 ****************************************************************************/

void test_server_file_changes(FAR void **state)
{
  static const char path[] = FS_DIR "/large.js";
  static const char get[]  = "GET /files/large.js HTTP/1.1\r\n" END;

  FAR struct http_server_s *server;
  FAR char *buffer;
  FAR char *body;
  size_t len;
  size_t i;
  bool closed;
  int fd;
  int sd;

  for (i = 0; i < sizeof(g_large); i++)
    {
      g_large[i] = i * 7 + i / 251;
    }

  test_mount();
  buffer = malloc(sizeof(g_large) + TEST_BUFSIZE);
  assert_non_null(buffer);
  assert_int_equal(http_server_open(&g_config, &server), 0);

  for (i = 0; i < 4; i++)
    {
      test_write(path, g_large, sizeof(g_large));
      fd = dup(0);
      close(fd);

      sd = test_connect(server);
      test_send(server, sd, get, sizeof(get) - 1, TEST_BUFSIZE);
      len = test_recv(server, sd, buffer, 200, 1, &closed);
      if (i == 1)
        {
          int out = open(path, O_WRONLY | O_APPEND | O_CLOEXEC);

          assert_true(out >= 0);
          assert_int_equal(write(out, g_large, 1000), 1000);
          close(out);
        }
      else if (i == 2)
        {
          assert_int_equal(truncate(path, 10000), 0);
        }

      if (i < 3)
        {
          size_t total;

          body = strstr(buffer, "\r\n\r\n");
          assert_non_null(body);
          body += 4;
          total = body - buffer + sizeof(g_large);
          len += test_recv(server, sd, &buffer[len], total + 100 - len,
                           i == 2 ? 0 : total - len, &closed);
          assert_int_equal(closed, i == 2);
          len  -= body - buffer;
          assert_non_null(strstr(buffer, "Content-Length: 20000\r\n"));
          assert_int_equal(len, i == 2 ? 10000 : sizeof(g_large));
          assert_memory_equal(body, g_large, len);
        }

      close(sd);
      for (len = 0; len < 100; len++)
        {
          http_server_poll(server, 1);
        }

      sd = dup(0);
      assert_int_equal(sd, fd);
      close(sd);
    }

  http_server_close(server);
  free(buffer);
  memset(g_large, 0, sizeof(g_large));
  assert_int_equal(umount(FS_MOUNT), 0);
}

#endif /* TEST_FILES */

#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET

/****************************************************************************
 * Name: test_server_ws_open
 *
 * Description:
 *   The request that opens a WebSocket.
 *
 ****************************************************************************/

void test_server_ws_open(FAR void **state)
{
  static const char * const requests[] =
    {
      WS_GET(""),
      WS_GET("?a=b"),
      "GET /ws HTTP/1.1\r\nOrigin: http://A\r\n" WS_UPGRADE WS_VERSION
      WS_KEY END,
      "GET /ws HTTP/1.1\r\n" HOST WS_VERSION WS_KEY
      "Origin: https://a\r\nconnection: keep-alive, upgrade\r\n"
      "upgrade: WebSocket\r\n\r\n"
    };

  FAR struct http_server_s *server;
  size_t i;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  for (i = 0; i < nitems(requests); i++)
    {
      memset(g_events, 0, sizeof(g_events));
      close(test_ws_connect(server, requests[i]));
      test_ws_ended(server);
    }

  for (i = 0; i < nitems(g_ws_errors); i++)
    {
      sd = test_connect(server);
      test_request(server, sd, &g_ws_errors[i], TEST_BUFSIZE);

      /* The connection still works after some of them */

      if (g_ws_errors[i].response != NULL)
        {
          test_request(server, sd, &g_cases[0], TEST_BUFSIZE);
        }

      close(sd);
    }

  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_ws_frames
 *
 * Description:
 *   Frames of the client, cut in pieces, and the ones that it receives.
 *
 ****************************************************************************/

void test_server_ws_frames(FAR void **state)
{
  static const size_t pieces[] =
    {
      TEST_BUFSIZE, 1, 5
    };

  FAR struct http_server_s *server;
  char request[TEST_BUFSIZE];
  char buffer[TEST_BUFSIZE];
  bool closed;
  bool end;
  size_t len;
  size_t i;
  size_t j;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  for (i = 0; i < nitems(g_ws_cases); i++)
    {
      FAR const struct test_ws_s *test = &g_ws_cases[i];

      /* Nothing follows a close */

      end = memchr(test->out, 0x88, test->outlen) != NULL;
      for (j = 0; j < nitems(pieces); j++)
        {
          memset(g_events, 0, sizeof(g_events));
          sd  = test_ws_connect(server, WS_GET(""));
          len = test_ws_mask(request, test->in, test->inlen);
          test_send(server, sd, request, len, pieces[j]);
          len = test_recv(server, sd, buffer, sizeof(buffer),
                          end ? 0 : test->outlen, &closed);
          if (len != test->outlen || memcmp(buffer, test->out, len) != 0)
            {
              print_message("case %zu, piece %zu\n", i, pieces[j]);
            }

          assert_int_equal(len, test->outlen);
          assert_memory_equal(buffer, test->out, len);
          assert_int_equal(closed, end);
          close(sd);

          test_ws_ended(server);
        }
    }

  /* A frame with no mask */

  sd = test_ws_connect(server, WS_GET(""));
  test_send(server, sd, "\x81\x04" "abcd", 6, TEST_BUFSIZE);
  test_recv(server, sd, buffer, sizeof(buffer), 0, &closed);
  assert_memory_equal(buffer, "\x88\x02\x03\xea", 4);
  close(sd);
  http_server_close(server);
}

/****************************************************************************
 * Name: test_server_ws_ready
 *
 * Description:
 *   Messages that the handler sends without a message from the client.
 *
 ****************************************************************************/

void test_server_ws_ready(FAR void **state)
{
  static const char out[] = "\x81\x01" "0" "\x81\x01" "1" "\x81\x01" "2";

  FAR struct http_server_s *server;
  char buffer[TEST_BUFSIZE];
  bool closed;
  int sd;
  int i;

  memset(g_events, 0, sizeof(g_events));
  assert_int_equal(http_server_open(&g_config, &server), 0);
  sd = test_ws_connect(server, WS_GET("?more"));
  test_recv(server, sd, buffer, sizeof(buffer), sizeof(out) - 1, &closed);
  assert_memory_equal(buffer, out, sizeof(out) - 1);
  close(sd);
  test_ws_ended(server);

  /* The client closes, and the handler has more to send */

  memset(g_events, 0, sizeof(g_events));
  sd = test_ws_connect(server, WS_GET("?endless"));
  assert_int_equal(test_ws_mask(buffer, "\x88\x00", 2), 6);
  test_send(server, sd, buffer, 6, 6);
  for (i = 0; i < TEST_MAXPOLLS &&
       recv(sd, buffer, sizeof(buffer), MSG_DONTWAIT) != 0; i++)
    {
      http_server_poll(server, 1);
    }

  assert_true(i < TEST_MAXPOLLS);
  close(sd);
  test_ws_ended(server);
  assert_int_equal(g_events[HTTP_EVENT_FINAL], 0);

  /* A file.  Its end is the end of the WebSocket. */

  assert_int_equal(pipe(g_pipe), 0);
  sd = test_ws_connect(server, WS_GET("?pipe"));
  assert_int_equal(write(g_pipe[1], "abc", 3), 3);
  test_recv(server, sd, buffer, sizeof(buffer), 5, &closed);
  assert_memory_equal(buffer, "\x82\x03" "abc", 5);
  assert_int_equal(write(g_pipe[1], "d", 1), 1);
  test_recv(server, sd, buffer, sizeof(buffer), 3, &closed);
  assert_memory_equal(buffer, "\x82\x01" "d", 3);
  close(g_pipe[1]);
  assert_int_equal(test_recv(server, sd, buffer, sizeof(buffer), 0,
                             &closed), 4);
  assert_memory_equal(buffer, "\x88\x02\x03\xe8", 4);
  close(sd);
  http_server_close(server);
  close(g_pipe[0]);
}

/****************************************************************************
 * Name: test_server_ws_large
 *
 * Description:
 *   Messages longer than all the buffers, in both directions.
 *
 ****************************************************************************/

void test_server_ws_large(FAR void **state)
{
  static const uint8_t heads[][14] =
    {
      {
        0x82, 0xfe, 0x4e, 0x20
      },
      {
        0x82, 0xff, 0, 0, 0, 0, 0, 1, 0x11, 0x70
      }
    };

  static const size_t lens[] =
    {
      20000, 70000
    };

  FAR struct http_server_s *server;
  struct test_client_s client;
  pthread_t thread;
  size_t len;
  size_t n;
  size_t i;
  int sd;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  sd = test_ws_connect(server, WS_GET("?count"));
  for (i = 0; i < nitems(lens); i++)
    {
      memset(g_events, 0, sizeof(g_events));
      g_received = 0;
      test_send(server, sd, (FAR const char *)heads[i], i == 0 ? 8 : 14,
                TEST_BUFSIZE);
      for (len = lens[i]; len > 0; len -= n)
        {
          n = MIN(len, 200);
          test_send(server, sd, g_large, n, n);
        }

      for (n = 0; n < TEST_MAXPOLLS && g_received < lens[i]; n++)
        {
          assert_int_equal(http_server_poll(server, 1), 0);
        }

      assert_int_equal(g_received, lens[i]);
      assert_int_equal(g_events[HTTP_EVENT_FINAL], 1);
    }

  /* A length that no message can have */

  test_send(server, sd, "\x82\xff\xff\0\0\0\0\0\0\0\0\0\0\0", 14,
            TEST_BUFSIZE);
  test_ws_ended(server);
  close(sd);

  for (i = 0; i < sizeof(g_large); i++)
    {
      g_large[i] = i * 7 + (i >> 8);
    }

  memset(&client, 0, sizeof(client));
  client.size   = sizeof(g_large) + 4;
  client.buffer = malloc(client.size);
  assert_non_null(client.buffer);
  client.sd = test_ws_connect(server, WS_GET("?large"));
  assert_int_equal(pthread_create(&thread, NULL, test_client_thread,
                                  &client), 0);
  for (i = 0; i < TEST_MAXPOLLS && !client.done; i++)
    {
      assert_int_equal(http_server_poll(server, 10), 0);
    }

  pthread_join(thread, NULL);
  close(client.sd);
  http_server_close(server);
  assert_int_equal(client.len, client.size);
  assert_memory_equal(client.buffer, "\x82\x7e\x4e\x20", 4);
  assert_memory_equal(&client.buffer[4], g_large, sizeof(g_large));
  free(client.buffer);
}

/****************************************************************************
 * Name: test_server_ws_ping
 *
 * Description:
 *   A client that does nothing stays connected while it answers the pings.
 *   One that disappears is closed.
 *
 ****************************************************************************/

void test_server_ws_ping(FAR void **state)
{
  FAR struct http_server_s *server;
  char buffer[TEST_BUFSIZE];
  char pong[8];
  bool closed;
  size_t len;
  int sd;
  int i;

  assert_int_equal(http_server_open(&g_config, &server), 0);
  sd  = test_ws_connect(server, WS_GET(""));
  len = test_ws_mask(pong, "\x8a\x00", 2);
  memset(g_events, 0, sizeof(g_events));
  for (i = 0; i < 3; i++)
    {
      test_recv(server, sd, buffer, sizeof(buffer), 2, &closed);
      assert_memory_equal(buffer, "\x89\x00", 2);
      test_send(server, sd, pong, len, TEST_BUFSIZE);
    }

  assert_int_equal(g_events[HTTP_EVENT_ABORTED], 0);

  /* One more ping, and then the end */

  assert_int_equal(test_recv(server, sd, buffer, sizeof(buffer), 0,
                             &closed), 2);
  assert_true(closed);
  assert_int_equal(g_events[HTTP_EVENT_ABORTED], 1);
  close(sd);
  http_server_close(server);
}

#endif /* CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET */
