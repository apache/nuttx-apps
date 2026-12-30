/****************************************************************************
 * apps/testing/net/webclient/webclient_protocol.c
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
#include <arpa/inet.h>
#include <netinet/in.h>
#include <errno.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>

#include "webclient_test.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define WCT_CHUNKED "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
#define WCT_HELLO   "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct wct_state_s
{
  struct wct_script_s script;
  struct webclient_context ctx;
  struct wct_server_s server;
  char buffer[512];
  char url[128];
  char text[70000];
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_setup and wct_teardown
 ****************************************************************************/

static int wct_setup(FAR void **state)
{
  *state = calloc(1, sizeof(struct wct_state_s));
  return *state == NULL ? -1 : 0;
}

static int wct_teardown(FAR void **state)
{
  free(*state);
  return 0;
}

/****************************************************************************
 * Name: wct_begin
 ****************************************************************************/

static FAR struct webclient_context *
wct_begin(FAR struct wct_state_s *s, FAR const struct wct_answer_s *answers,
          int nanswers, FAR const char *url)
{
  if (answers != NULL)
    {
      WCT_NEEDS_TLS();
    }

  wct_script_init(&s->script, answers, nanswers);
  wct_prepare(&s->ctx, &s->script, s->buffer, sizeof(s->buffer));
  s->ctx.url = url;
  return &s->ctx;
}

/****************************************************************************
 * Name: test_framing
 ****************************************************************************/

static void test_framing(FAR void **state)
{
  wct_test_case(*state);
}

/****************************************************************************
 * Name: test_trailer_lengths
 *
 * Description:
 *   A long line in the trailer, long data after a chunk, and a long
 *   extension of a chunk
 *
 ****************************************************************************/

static void test_trailer_lengths(FAR void **state)
{
  static const size_t lengths[] =
  {
    CONFIG_WEBCLIENT_MAXHTTPLINE - 3, CONFIG_WEBCLIENT_MAXHTTPLINE - 2,
    CONFIG_WEBCLIENT_MAXHTTPLINE - 1, CONFIG_WEBCLIENT_MAXHTTPLINE,
    CONFIG_WEBCLIENT_MAXHTTPLINE + 1, 1000, 60000
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answer;
  size_t len;
  int ret;
  int i;

  for (i = 0; i < nitems(lengths); i++)
    {
      strlcpy(s->text, WCT_CHUNKED "5\r\nhello\r\n0\r\n", 128);
      len = strlen(s->text);
      memset(s->text + len, 'A', lengths[i]);
      s->text[len + 1] = ':';
      strlcpy(s->text + len + lengths[i], "\r\n\r\n", 8);
      answer.data = s->text;
      answer.len  = strlen(s->text);
      answer.end  = 0;
      ctx = wct_begin(s, &answer, 1, "https://a.test/");
      ret = wct_perform(ctx, &s->script);
      assert_true(ret == 0 || ret == -E2BIG);
      assert_string_equal(s->script.body, "hello");

      strlcpy(s->text, WCT_CHUNKED "5\r\nhello", 128);
      len = strlen(s->text);
      memset(s->text + len, 'A', lengths[i]);
      strlcpy(s->text + len + lengths[i], "\r\n0\r\n\r\n", 8);
      answer.len = strlen(s->text);
      ctx = wct_begin(s, &answer, 1, "https://a.test/");
      ret = wct_perform(ctx, &s->script);
      assert_true(ret == -EPROTO || ret == -E2BIG);

      strlcpy(s->text, WCT_CHUNKED "5;", 128);
      len = strlen(s->text);
      memset(s->text + len, 'A', lengths[i]);
      strlcpy(s->text + len + lengths[i], "\r\nhello\r\n0\r\n\r\n", 32);
      answer.len = strlen(s->text);
      ctx = wct_begin(s, &answer, 1, "https://a.test/");
      ret = wct_perform(ctx, &s->script);
      assert_int_equal(ret, 0);
      assert_string_equal(s->script.body, "hello");
    }
}

/****************************************************************************
 * Name: test_pause_in_trailer
 *
 * Description:
 *   A client that does not block, and a pause of the server after the data
 *   of a chunk, in the trailer or before the end
 *
 ****************************************************************************/

static void test_pause_in_trailer(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER(WCT_CHUNKED "5\r\nhello\r\n0\r\nX: 1\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
  size_t i;

  WCT_NEEDS_NONBLOCKING();
  for (i = strlen(WCT_CHUNKED) + 8; i <= answers[0].len; i++)
    {
      wct_begin(s, answers, 1, NULL);
      s->script.pause = i;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      ctx->url = "https://a.test/";
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_string_equal(s->script.body, "hello");
    }
}

/****************************************************************************
 * Name: wct_once
 *
 * Description:
 *   A request body as from a file: it is given once, and then nothing.
 *
 ****************************************************************************/

static int wct_once(FAR void *buffer, FAR size_t *sizep,
                    FAR const void * FAR *datap, size_t reqsize,
                    FAR void *arg)
{
  FAR int *given = arg;

  *sizep = *given ? 0 : 4;
  memcpy(buffer, "data", *sizep);
  *given = 1;
  return 0;
}

/****************************************************************************
 * Name: test_redirect_body_once
 *
 * Description:
 *   A redirection of a request with such a body ends with an error.  But
 *   after 303 the next request is GET, and does not need it.
 *
 ****************************************************************************/

static void test_redirect_body_once(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 307 Temporary Redirect\r\nLocation: /x\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  static const struct wct_answer_s other[] =
  {
    WCT_ANSWER("HTTP/1.1 303 See Other\r\nLocation: /x\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int given = 0;

  WCT_NEEDS_UPLOAD();
  WCT_NEEDS_REDIRECT();

  ctx = wct_begin(s, answers, 2, "https://a.test/");
  ctx->method            = "POST";
  ctx->body_callback     = wct_once;
  ctx->body_callback_arg = &given;
  ctx->bodylen           = 4;
  assert_int_equal(wct_perform(ctx, &s->script), -EIO);

  given = 0;
  ctx = wct_begin(s, other, 2, "https://a.test/");
  ctx->method            = "POST";
  ctx->body_callback     = wct_once;
  ctx->body_callback_arg = &given;
  ctx->bodylen           = 4;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(strncmp(s->script.request, "GET /x HTTP/1.1\r\n", 17), 0);
  assert_null(strstr(s->script.request, "Content-Length"));
  assert_string_equal(strstr(s->script.request, "\r\n\r\n"), "\r\n\r\n");
}

/****************************************************************************
 * Name: wct_small_sink
 *
 * Description:
 *   Double buffering, with a second buffer that is smaller
 *
 ****************************************************************************/

static int wct_small_sink(FAR char **buffer, int offset, int datend,
                          FAR int *buflen, FAR void *arg)
{
  FAR char **small = arg;

  *buffer = *small;
  *buflen = 16;
  return 0;
}

/****************************************************************************
 * Name: test_swap_with_chunks
 *
 * Description:
 *   A server that sends chunks to a request of HTTP/1.0, where the
 *   application can change the buffer.  This is an error with chunks.
 *
 ****************************************************************************/

static void test_swap_with_chunks(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER(WCT_CHUNKED "5\r\nhello\r\n5\r\nworld\r\n0\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR char *small;

  small = calloc(1, 16);
  assert_non_null(small);
  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->protocol_version  = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  ctx->sink_callback     = wct_small_sink;
  ctx->sink_callback_arg = &small;
  assert_int_equal(wct_perform(ctx, &s->script), -EINVAL);
  free(small);
}

/****************************************************************************
 * Name: test_redirect_headers
 *
 * Description:
 *   After a redirection to another server, Authorization, Cookie and
 *   Proxy-Authorization of the application are not sent.  To the same server
 *   they are.
 *
 ****************************************************************************/

static void test_redirect_headers(FAR void **state)
{
  static const struct wct_answer_s other[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: https://b.test/\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  static const struct wct_answer_s port[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: https://a.test:1/\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  static const struct wct_answer_s same[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: https://a.test/x\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  static const struct wct_answer_s back[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: https://b.test/\r\n\r\n"),
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: https://a.test/\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  static const char *headers[] =
  {
    "X-Test: 1",
    "Authorization: Basic eA==",
    "cookie: a=1",
    "Proxy-authorization: Basic eQ=="
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  bool sent;
  int i;
  int j;

  WCT_NEEDS_REDIRECT();

  for (i = 0; i < 3; i++)
    {
      ctx = wct_begin(s, i == 0 ? other : i == 1 ? port : same, 2,
                      "https://a.test/");
      ctx->headers  = headers;
      ctx->nheaders = nitems(headers);
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      for (j = 0; j < nitems(headers); j++)
        {
          sent = strstr(s->script.request, headers[j]) != NULL;
          assert_int_equal(sent, i == 2 || j == 0);
        }
    }

  /* The other server has decided what the first one is asked for */

  ctx = wct_begin(s, back, 3, "https://a.test/");
  ctx->headers  = headers;
  ctx->nheaders = nitems(headers);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.last, "a.test:443");
  for (j = 0; j < nitems(headers); j++)
    {
      sent = strstr(s->script.request, headers[j]) != NULL;
      assert_int_equal(sent, j == 0);
    }
}

/****************************************************************************
 * Name: test_redirect_body_headers
 *
 * Description:
 *   After a 303 the request has no body any more, and no headers of the
 *   application for it.  After a 307 it has both.
 *
 ****************************************************************************/

static void test_redirect_body_headers(FAR void **state)
{
  static const struct wct_answer_s answers[][2] =
  {
    {
      WCT_ANSWER("HTTP/1.1 303 See Other\r\nLocation: /x\r\n\r\n"),
      WCT_ANSWER(WCT_HELLO)
    },
    {
      WCT_ANSWER("HTTP/1.1 307 Temporary Redirect\r\n"
                 "Location: /x\r\n\r\n"),
      WCT_ANSWER(WCT_HELLO)
    }
  };

  static const char * const headers[] =
  {
    "Content-Type: text/plain",
    "content-encoding: gzip",
    "Transfer-Encoding: chunked",
    "X-Content-Test: 1",
    "Content: 1"
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int i;
  int j;

  WCT_NEEDS_UPLOAD();
  WCT_NEEDS_REDIRECT();

  for (i = 0; i < 2; i++)
    {
      ctx = wct_begin(s, answers[i], 2, "https://a.test/");
      ctx->method   = "POST";
      ctx->headers  = headers;
      ctx->nheaders = nitems(headers);
      webclient_set_static_body(ctx, "data", 4);
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(strstr(s->script.request, "data") != NULL, i == 1);
      for (j = 0; j < nitems(headers); j++)
        {
          assert_int_equal(strstr(s->script.request, headers[j]) != NULL,
                           i == 1 || j >= 3);
        }
    }
}

/****************************************************************************
 * Name: test_redirect_other_scheme
 *
 * Description:
 *   The name and the port are the same, but not the scheme.  This is another
 *   server too.
 *
 ****************************************************************************/

static void test_redirect_other_scheme(FAR void **state)
{
  static const struct wct_answer_s hello[] =
  {
    WCT_ANSWER(WCT_HELLO)
  };

  static const char *header = "Authorization: Basic eA==";
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answer;

  WCT_NEEDS_TLS();
  WCT_NEEDS_REDIRECT();

  /* The port is known after the start, so the answer is written then */

  memset(&answer, 0, sizeof(answer));
  answer.data = s->text;
  answer.len  = 1;
  ctx = wct_begin(s, hello, 1, s->url);
  wct_server_start(&s->server, &answer, 1);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u/", s->server.port);
  snprintf(s->text, sizeof(s->text), "HTTP/1.1 302 Found\r\n"
           "Location: https://127.0.0.1:%u/x\r\n\r\n", s->server.port);
  answer.len = strlen(s->text);

  ctx->headers  = &header;
  ctx->nheaders = 1;
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_non_null(strstr(s->server.requests, header));
  assert_non_null(strstr(s->script.request, "GET /x HTTP/1.1\r\n"));
  assert_null(strstr(s->script.request, header));
}

/****************************************************************************
 * Name: test_redirect_https_to_http
 *
 * Description:
 *   This is followed too, without the headers for the first server.
 *
 ****************************************************************************/

static void test_redirect_https_to_http(FAR void **state)
{
  static const struct wct_answer_s hello[] =
  {
    WCT_ANSWER(WCT_HELLO)
  };

  static const char *header = "Cookie: a=1";
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answer;
  int ret;

  WCT_NEEDS_TLS();
  WCT_NEEDS_REDIRECT();

  wct_server_start(&s->server, hello, 1);
  snprintf(s->text, sizeof(s->text), "HTTP/1.1 302 Found\r\n"
           "Location: http://127.0.0.1:%u/x\r\n\r\n", s->server.port);
  answer.data = s->text;
  answer.len  = strlen(s->text);
  answer.end  = 0;
  ctx = wct_begin(s, &answer, 1, "https://127.0.0.1/");
  ctx->headers  = &header;
  ctx->nheaders = 1;
  ret = wct_perform(ctx, &s->script);
  wct_server_stop(&s->server);
  assert_int_equal(ret, 0);
  assert_int_equal(s->server.naccept, 1);
  assert_string_equal(s->script.body, "hello");
  assert_non_null(strstr(s->script.request, header));
  assert_null(strstr(s->server.requests, header));
}

/****************************************************************************
 * Name: wct_tunnel functions
 *
 * Description:
 *   In place of TLS in a tunnel, send the plain text
 *
 ****************************************************************************/

static int wct_tunnel_init(FAR void *ctx, FAR struct webclient_conn_s *conn,
                           FAR const char *hostname,
                           unsigned int timeout_second,
                           FAR struct webclient_tls_connection **connp)
{
  *connp = (FAR struct webclient_tls_connection *)conn;
  return 0;
}

static ssize_t wct_tunnel_send(FAR void *ctx,
                               FAR struct webclient_tls_connection *conn,
                               FAR const void *buf, size_t len)
{
  return webclient_conn_send((FAR struct webclient_conn_s *)conn, buf, len);
}

static ssize_t wct_tunnel_recv(FAR void *ctx,
                               FAR struct webclient_tls_connection *conn,
                               FAR void *buf, size_t len)
{
  return webclient_conn_recv((FAR struct webclient_conn_s *)conn, buf, len);
}

static int wct_tunnel_close(FAR void *ctx,
                            FAR struct webclient_tls_connection *conn)
{
  webclient_conn_close((FAR struct webclient_conn_s *)conn);
  webclient_conn_free((FAR struct webclient_conn_s *)conn);
  return 0;
}

static const struct webclient_tls_ops g_tunnel_ops =
{
  .send            = wct_tunnel_send,
  .recv            = wct_tunnel_recv,
  .close           = wct_tunnel_close,
  .init_connection = wct_tunnel_init,
};

/****************************************************************************
 * Name: wct_tunnel_again
 ****************************************************************************/

static int wct_tunnel_again(FAR void *ctx, FAR struct webclient_conn_s *conn,
                            FAR const char *hostname,
                            unsigned int timeout_second,
                            FAR struct webclient_tls_connection **connp)
{
  return -EAGAIN;
}

/****************************************************************************
 * Name: test_proxy_again
 *
 * Description:
 *   A TLS layer that does not block, and cannot finish at once in the
 *   tunnel.  This is not implemented, so it is the end of the request.
 *
 ****************************************************************************/

static void test_proxy_again(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 200 OK\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct webclient_tls_ops ops = g_wct_tls_ops;
  int ret;

  WCT_NEEDS_TLS();
  WCT_NEEDS_NONBLOCKING();
  WCT_NEEDS_PROXY();

  ops.init_connection = wct_tunnel_again;
  ctx = wct_begin(s, answers, 1, "https://a.test/x");
  wct_server_start(&s->server, answers, 1);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u", s->server.port);
  ctx->tls_ops = &ops;
  ctx->proxy   = s->url;
  ctx->flags  |= WEBCLIENT_FLAG_NON_BLOCKING;
  while ((ret = webclient_perform(ctx)) == -EAGAIN)
    {
      assert_int_equal(wct_wait(ctx, 10000), 1);
    }

  assert_int_equal(ret, -ENOTSUP);
  assert_int_equal(s->script.nconnect, 0);
  wct_server_stop(&s->server);
}

/****************************************************************************
 * Name: test_proxy_headers
 *
 * Description:
 *   proxy_headers are for the proxy, and all of them.  They are not in the
 *   request that goes through the tunnel to the server.  Only that one has
 *   the body.
 *
 ****************************************************************************/

static void test_proxy_headers(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER_END("HTTP/1.1 200 OK\r\n\r\n", WCT_SAME_CONNECTION),
    WCT_ANSWER(WCT_HELLO)
  };

  static const char *headers[] =
  {
    "Proxy-Authorization: Basic eA==", "Cookie: proxy=1"
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR char *second;
  FAR char *found;
  int i;

  WCT_NEEDS_TLS();
  WCT_NEEDS_UPLOAD();
  WCT_NEEDS_PROXY();

  ctx = wct_begin(s, NULL, 0, "https://a.test/x");
  wct_server_start(&s->server, answers, 2);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u", s->server.port);
  ctx->tls_ops        = &g_tunnel_ops;
  ctx->proxy          = s->url;
  ctx->proxy_headers  = headers;
  ctx->proxy_nheaders = nitems(headers);
  ctx->method         = "POST";
  webclient_set_static_body(ctx, "a=1&b=2", 7);
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  second = strstr(s->server.requests, "\r\n\r\n");
  assert_non_null(second);
  for (i = 0; i < nitems(headers); i++)
    {
      found = strstr(s->server.requests, headers[i]);
      assert_non_null(found);
      assert_true(found < second);
      assert_null(strstr(second, headers[i]));
    }

  found = strstr(s->server.requests, "Content-Length: ");
  assert_non_null(found);
  assert_true(found > second);
  assert_int_equal(strncmp(found, "Content-Length: 7\r\n", 19), 0);
  assert_string_equal(strstr(found, "\r\n\r\n"), "\r\n\r\na=1&b=2");
}

/****************************************************************************
 * Name: test_tunnel_with_chunks
 *
 * Description:
 *   A proxy that sends a complete chunked body in its answer to CONNECT.
 *   There is no such body: the tunnel begins after the header.
 *
 ****************************************************************************/

static void test_tunnel_with_chunks(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER(WCT_CHUNKED "0\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR struct webclient_conn_s *conn = NULL;
  char data[8];
  size_t len = 0;
  ssize_t ret;

  WCT_NEEDS_PROXY();

  /* The library makes the tunnel for https: the end of the connection comes
   * before an answer of the server.
   */

  ctx = wct_begin(s, NULL, 0, "https://a.test/x");
  wct_server_start(&s->server, answers, 1);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u", s->server.port);
  ctx->tls_ops = &g_tunnel_ops;
  ctx->proxy   = s->url;
  ret = webclient_perform(ctx);
  wct_server_stop(&s->server);
  assert_true(ret < 0);
  assert_int_equal(s->script.bodylen, 0);

  /* The application makes it */

  ctx = wct_begin(s, NULL, 0, NULL);
  wct_server_start(&s->server, answers, 1);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u", s->server.port);
  ctx->flags             |= WEBCLIENT_FLAG_TUNNEL;
  ctx->method             = "CONNECT";
  ctx->tls_ops            = NULL;
  ctx->proxy              = s->url;
  ctx->tunnel_target_host = "a.test";
  ctx->tunnel_target_port = 22;
  assert_int_equal(webclient_perform(ctx), 0);
  assert_int_equal(ctx->http_status, 200);
  webclient_get_tunnel(ctx, &conn);
  assert_non_null(conn);
  while ((ret = webclient_conn_recv(conn, data + len,
                                    sizeof(data) - len)) > 0)
    {
      len += ret;
    }

  webclient_conn_close(conn);
  webclient_conn_free(conn);
  wct_server_stop(&s->server);
  assert_int_equal(len, 5);
  assert_memory_equal(data, "0\r\n\r\n", 5);
}

/****************************************************************************
 * Name: test_second_call
 *
 * Description:
 *   A context that is used again after the end of the request.  This is an
 *   assertion if they are enabled.  Without them a second call is a new
 *   request, and the other functions do nothing.
 *
 ****************************************************************************/

static void test_second_call(FAR void **state)
{
#ifdef CONFIG_DEBUG_ASSERTIONS
  skip();
#else
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER_END("", WCT_KEEP_OPEN),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct webclient_poll_info info;

  WCT_NEEDS_NONBLOCKING();

  /* The second call is a new request */

  ctx = wct_begin(s, NULL, 0, s->url);
  wct_server_start(&s->server, answers, 2);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u", s->server.port);
  ctx->tls_ops     = NULL;
  ctx->timeout_sec = 1;
  assert_int_equal(webclient_perform(ctx), -EAGAIN);
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_int_equal(s->server.naccept, 2);
  assert_int_equal(ctx->http_status, 200);
  assert_string_equal(s->script.body, "hello");

  /* The other functions do nothing after the end */

  ctx = wct_begin(s, &answers[1], 1, "https://a.test/");
  ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
  assert_int_equal(webclient_perform(ctx), 0);
  assert_int_equal(webclient_get_poll_info(ctx, &info), -EINVAL);
  webclient_abort(ctx);
  webclient_abort(ctx);
  assert_int_equal(s->script.nclose, 1);
#endif
}

/****************************************************************************
 * Name: test_closed_connection
 *
 * Description:
 *   A server that resets the connection before the library sends.  This is
 *   an error of the request, and no SIGPIPE.
 *
 ****************************************************************************/

static volatile sig_atomic_t g_nsigpipe;

static void wct_sigpipe(int signo)
{
  g_nsigpipe++;
}

static void test_closed_connection(FAR void **state)
{
  struct webclient_conn_s conn;
  struct sockaddr_in addr;
  struct sigaction act;
  struct sigaction old;
  struct linger linger;
  struct pollfd pfd;
  socklen_t len = sizeof(addr);
  ssize_t ret;
  int listenfd;
  int fd;
  int i;

  listenfd = socket(AF_INET, SOCK_STREAM, 0);
  assert_true(listenfd >= 0);
  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  assert_int_equal(bind(listenfd, (FAR struct sockaddr *)&addr,
                        sizeof(addr)), 0);
  assert_int_equal(listen(listenfd, 1), 0);
  assert_int_equal(getsockname(listenfd, (FAR struct sockaddr *)&addr,
                               &len), 0);

  memset(&conn, 0, sizeof(conn));
  conn.sockfd = socket(AF_INET, SOCK_STREAM, 0);
  assert_true(conn.sockfd >= 0);
  assert_int_equal(connect(conn.sockfd, (FAR struct sockaddr *)&addr,
                           sizeof(addr)), 0);
  fd = accept(listenfd, NULL, NULL);
  assert_true(fd >= 0);
  linger.l_onoff  = 1;
  linger.l_linger = 0;
  assert_int_equal(setsockopt(fd, SOL_SOCKET, SO_LINGER, &linger,
                              sizeof(linger)), 0);
  close(fd);
  close(listenfd);

  /* Wait until this side knows it */

  memset(&pfd, 0, sizeof(pfd));
  pfd.fd     = conn.sockfd;
  pfd.events = POLLIN;
  assert_int_equal(poll(&pfd, 1, 10000), 1);

  g_nsigpipe = 0;
  memset(&act, 0, sizeof(act));
  act.sa_handler = wct_sigpipe;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(SIGPIPE, &act, &old), 0);

  /* The first one can also give the error of the connection */

  for (i = 0; i < 2; i++)
    {
      ret = webclient_conn_send(&conn, "x", 1);
      assert_true(ret == -EPIPE || (i == 0 && ret == -ECONNRESET));
    }

  sigaction(SIGPIPE, &old, NULL);
  webclient_conn_close(&conn);
  assert_int_equal(g_nsigpipe, 0);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

#define WCT_TEST(f) \
  cmocka_unit_test_setup_teardown(f, wct_setup, wct_teardown)

int wct_protocol_tests(void)
{
  static const struct CMUnitTest others[] =
  {
    WCT_TEST(test_trailer_lengths),
    WCT_TEST(test_pause_in_trailer),
    WCT_TEST(test_redirect_body_once),
    WCT_TEST(test_swap_with_chunks),
    WCT_TEST(test_redirect_headers),
    WCT_TEST(test_redirect_body_headers),
    WCT_TEST(test_redirect_other_scheme),
    WCT_TEST(test_redirect_https_to_http),
    WCT_TEST(test_proxy_headers),
    WCT_TEST(test_proxy_again),
    WCT_TEST(test_tunnel_with_chunks),
    WCT_TEST(test_second_call),
    WCT_TEST(test_closed_connection),
  };

  FAR struct CMUnitTest *cases;
  int ret;
  int i;

  cases = calloc(g_wct_nframing_cases, sizeof(*cases));
  if (cases == NULL)
    {
      return -1;
    }

  for (i = 0; i < g_wct_nframing_cases; i++)
    {
      cases[i].name          = g_wct_framing_cases[i].name;
      cases[i].test_func     = test_framing;
      cases[i].initial_state = (FAR void *)&g_wct_framing_cases[i];
    }

  ret  = _cmocka_run_group_tests("framing", cases, g_wct_nframing_cases,
                                 NULL, NULL);
  free(cases);
  ret += cmocka_run_group_tests_name("protocol", others, NULL, NULL);
  return ret;
}
