/****************************************************************************
 * apps/testing/nettest/http/test_webclient.c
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

/* The tests give the client a transport of their own (webclient_tls_ops), so
 * that they need no network and control how the response is cut in pieces.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/param.h>
#include <sys/socket.h>

#include <arpa/inet.h>
#include <errno.h>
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
#include <unistd.h>
#include <cmocka.h>

#include "netutils/webclient.h"

#include "test_http.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_BUFSIZE    512
#define TEST_MAXCALLS   100000
#define TEST_MAXRETRIES 10000

#define TEST_URL        "https://host/dir/file?q=1"

#define STATUS_OK       "HTTP/1.1 200 OK\r\n"
#define CHUNKED         "Transfer-Encoding: chunked\r\n\r\n"

#define TEST_CASE(...)  { __VA_ARGS__ }

/* The two implementations of the client do not have the same result for all
 * responses: the first one is for NETUTILS_WEBCLIENT_NG.  There, the end of
 * the body is the end of the response, the space after the status can be
 * missing, and Location only matters for a redirect.
 */

#ifdef CONFIG_NETUTILS_WEBCLIENT_NG
#  define TEST_RESULT(ng, uip) (ng)
#else
#  define TEST_RESULT(ng, uip) (uip)
#endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_peer_s
{
  FAR const char * const *responses; /* One response for each connection */
  size_t nresponses;
  FAR const char *port;              /* NULL if it is the default one */
  size_t nconnects;
  size_t ncloses;
  size_t pos;                        /* Position in the current response */
  size_t piece;                      /* Most bytes in one send() or recv() */
  bool nonblock;                     /* Every second call returns -EAGAIN */
  unsigned int ncalls;

  char request[2 * TEST_BUFSIZE];
  size_t requestlen;
  char body[TEST_BUFSIZE];
  size_t bodylen;
  unsigned int nheaders;
  unsigned int ntruncated;
  int sink_ret;

  /* If not NULL, test_header() adds the lines here */

  FAR char *lines;
  FAR struct webclient_context *ctx;
};

struct test_proxy_s
{
  int sd;                            /* The listening socket */
  char request[TEST_BUFSIZE];
};

struct test_first_s
{
  FAR const char *url;
  FAR const char *request;           /* The start of the request */
};

struct test_case_s
{
  FAR const char *response;
  FAR const char *body;
  int ret;
  unsigned int status;
};

struct test_line_s
{
  FAR const char *start;             /* The text before the long part */
  FAR const char *end;               /* The text after it */
  int ret;
  unsigned int ntruncated;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const size_t g_pieces[] =
{
  TEST_BUFSIZE, 1, 2, 3, 7
};

static const struct test_case_s g_cases[] =
{
  /* The length of the body */

  TEST_CASE(STATUS_OK "Content-Length: 5\r\n\r\nhello", "hello", 0, 200),
  TEST_CASE(STATUS_OK "content-length: 0\r\n\r\n", "", 0, 200),
  TEST_CASE(STATUS_OK "\r\nhello", "hello", 0, 200),
  TEST_CASE("HTTP/1.0 200 OK\r\n\r\nhello", "hello", 0, 200),
  TEST_CASE("HTTP/1.1 404 Not Found\r\n\r\nno", "no", 0, 404),
  TEST_CASE(STATUS_OK "Content-Length: 6\r\n\r\nhello", NULL, -EPROTO, 200),
  TEST_CASE(STATUS_OK "Content-Length: 4\r\n\r\nhello", NULL,
            TEST_RESULT(0, -EPROTO), 200),
  TEST_CASE(STATUS_OK "Content-Length: x\r\n\r\nhello", NULL, -EINVAL, 200),
  TEST_CASE(STATUS_OK "Content-Length: -1\r\n\r\nhello", NULL, -EINVAL, 200),
  TEST_CASE(STATUS_OK "Content-Length: 5 5\r\n\r\nhello", NULL, -EINVAL,
            200),
  TEST_CASE(STATUS_OK "Content-Length: \r\n\r\nhello", NULL, -EINVAL, 200),
  TEST_CASE(STATUS_OK "Content-Length: 99999999999999999999\r\n\r\nhello",
            NULL, -ERANGE, 200),
  TEST_CASE(STATUS_OK "Content-Length:4\r\n\r\nhello", NULL,
            TEST_RESULT(0, -EPROTO), 200),
  TEST_CASE(STATUS_OK "CONTENT-LENGTH: \t 5 \t\r\n\r\nhello", "hello", 0,
            200),

  /* The status line */

  TEST_CASE("", NULL, -ECONNABORTED, 0),
  TEST_CASE("HTTP/1.1 200", NULL, -ECONNABORTED, 0),
  TEST_CASE("HTTP/2.0 200 OK\r\n\r\n", NULL, -ECONNABORTED, 0),
  TEST_CASE("HTTP/1.1 200\r\n\r\n", NULL, TEST_RESULT(0, -EINVAL),
            TEST_RESULT(200, 0)),
  TEST_CASE("HTTP/1.1 OK\r\n\r\n", NULL, -EINVAL, 0),
  TEST_CASE("HTTP/1.1200 OK\r\n\r\n", NULL, -EINVAL, 0),

  /* The headers */

  TEST_CASE(STATUS_OK "Server: x\r\n", NULL, -ECONNABORTED, 200),
  TEST_CASE(STATUS_OK "Server: x\n\r\n", NULL, -EPROTO, 200),
  TEST_CASE(STATUS_OK "Server\r\n\r\n", NULL,
            TEST_RESULT(-EPROTO, -E2BIG), 200),
  TEST_CASE(STATUS_OK "Transfer-Encoding: gzip\r\n\r\n", NULL, -EPROTO, 200),

  /* Chunks */

  TEST_CASE(STATUS_OK CHUNKED "4\r\nWiki\r\n5\r\npedia\r\n0\r\n\r\n",
            "Wikipedia", 0, 200),
  TEST_CASE(STATUS_OK CHUNKED "00A;a=b\r\n0123456789\r\n0;c\r\n\r\n",
            "0123456789", 0, 200),
  TEST_CASE(STATUS_OK CHUNKED "1\r\nx\r\n0\r\nName: value\r\nTwo: y\r\n\r\n",
            "x", 0, 200),
  TEST_CASE(STATUS_OK CHUNKED "0\r\n\r\n", "", 0, 200),
  TEST_CASE(STATUS_OK CHUNKED "1\r\nx\r\n", NULL, -ECONNABORTED, 200),
  TEST_CASE(STATUS_OK CHUNKED "5\r\nx", NULL, -ECONNABORTED, 200),
  TEST_CASE(STATUS_OK CHUNKED "1\r\nx\r\n0\r\n", NULL, -ECONNABORTED, 200),
  TEST_CASE(STATUS_OK CHUNKED "\r\n", NULL, -EPROTO, 200),
  TEST_CASE(STATUS_OK CHUNKED "1\nx\r\n0\r\n\r\n", NULL, -EPROTO, 200),
  TEST_CASE(STATUS_OK CHUNKED "z\r\nx\r\n0\r\n\r\n", NULL, -EINVAL, 200),
  TEST_CASE(STATUS_OK CHUNKED "0x1\r\nx\r\n0\r\n\r\n", NULL, -EINVAL, 200),
  TEST_CASE(STATUS_OK CHUNKED "11111111111111111\r\n", NULL, -ERANGE, 200),
  TEST_CASE(STATUS_OK CHUNKED "1\r\nxy\r\n0\r\n\r\n", NULL, -EPROTO, 200),
  TEST_CASE(STATUS_OK CHUNKED "1\r\nx\r\n0\r\n\r\nmore", NULL,
            TEST_RESULT(0, -EPROTO), 200),
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_would_block
 ****************************************************************************/

static bool test_would_block(FAR struct test_peer_s *peer)
{
  /* Also find a client that never ends */

  assert_true(++peer->ncalls < TEST_MAXCALLS);
  return peer->nonblock && (peer->ncalls & 1) != 0;
}

/****************************************************************************
 * Name: test_connect
 ****************************************************************************/

static int test_connect(FAR void *ctx, FAR const char *hostname,
                        FAR const char *port, unsigned int timeout_second,
                        FAR struct webclient_tls_connection **connp)
{
  FAR struct test_peer_s *peer = ctx;

  assert_true(peer->nconnects < peer->nresponses);
  assert_string_equal(port, peer->port != NULL ? peer->port : "443");
  peer->nconnects++;
  peer->pos = 0;
  *connp = ctx;
  return 0;
}

/****************************************************************************
 * Name: test_send
 ****************************************************************************/

static ssize_t test_send(FAR void *ctx,
                         FAR struct webclient_tls_connection *conn,
                         FAR const void *buf, size_t len)
{
  FAR struct test_peer_s *peer = ctx;

  if (test_would_block(peer))
    {
      return -EAGAIN;
    }

  len = MIN(len, peer->piece);
  assert_true(peer->requestlen + len < sizeof(peer->request));
  memcpy(&peer->request[peer->requestlen], buf, len);
  peer->requestlen += len;
  return len;
}

/****************************************************************************
 * Name: test_recv
 ****************************************************************************/

static ssize_t test_recv(FAR void *ctx,
                         FAR struct webclient_tls_connection *conn,
                         FAR void *buf, size_t len)
{
  FAR struct test_peer_s *peer = ctx;
  FAR const char *response = peer->responses[peer->nconnects - 1];

  if (test_would_block(peer))
    {
      return -EAGAIN;
    }

  len = MIN(len, peer->piece);
  len = MIN(len, strlen(response) - peer->pos);
  memcpy(buf, &response[peer->pos], len);
  peer->pos += len;
  return len;
}

/****************************************************************************
 * Name: test_close
 ****************************************************************************/

static int test_close(FAR void *ctx,
                      FAR struct webclient_tls_connection *conn)
{
  FAR struct test_peer_s *peer = ctx;

  peer->ncloses++;
  return 0;
}

/****************************************************************************
 * Name: test_init_connection
 ****************************************************************************/

static int test_init_connection(FAR void *ctx,
                                FAR struct webclient_conn_s *conn,
                                FAR const char *hostname,
                                unsigned int timeout_second,
                                FAR struct webclient_tls_connection **connp)
{
  return -ENOTSUP;
}

static const struct webclient_tls_ops g_peer_ops =
{
  .connect = test_connect,
  .send    = test_send,
  .recv    = test_recv,
  .close   = test_close,
  .init_connection = test_init_connection,
};

/****************************************************************************
 * Name: test_proxy_thread
 ****************************************************************************/

static FAR void *test_proxy_thread(FAR void *arg)
{
  static const char response[] = "HTTP/1.1 403 Forbidden\r\n\r\n";

  FAR struct test_proxy_s *proxy = arg;
  size_t len = 0;
  ssize_t ret;
  int sd;

  sd = accept4(proxy->sd, NULL, NULL, SOCK_CLOEXEC);
  if (sd >= 0)
    {
      while (strstr(proxy->request, "\r\n\r\n") == NULL)
        {
          ret = recv(sd, &proxy->request[len],
                     sizeof(proxy->request) - 1 - len, 0);
          if (ret <= 0)
            {
              break;
            }

          len += ret;
        }

      send(sd, response, sizeof(response) - 1, 0);
      close(sd);
    }

  return NULL;
}

/****************************************************************************
 * Name: test_sink
 ****************************************************************************/

static int test_sink(FAR char **buffer, int offset, int datend,
                     FAR int *buflen, FAR void *arg)
{
  FAR struct test_peer_s *peer = arg;
  size_t len = datend - offset;

  assert_true(peer->bodylen + len < sizeof(peer->body));
  memcpy(&peer->body[peer->bodylen], *buffer + offset, len);
  peer->bodylen += len;
  return peer->sink_ret;
}

/****************************************************************************
 * Name: test_header
 ****************************************************************************/

static int test_header(FAR const char *line, bool truncated, FAR void *arg)
{
  FAR struct test_peer_s *peer = arg;

  if (peer->lines != NULL)
    {
      strlcat(peer->lines, line, TEST_BUFSIZE);
      strlcat(peer->lines, "|", TEST_BUFSIZE);
      if (line[0] == '\0' && peer->ctx->http_status == 303)
        {
          peer->ctx->method  = "GET";
          peer->ctx->bodylen = 0;
        }

      return 0;
    }

  assert_non_null(strchr(line, ':'));
  peer->nheaders++;
  peer->ntruncated += truncated;
  return 0;
}

/****************************************************************************
 * Name: test_peer_init
 ****************************************************************************/

static void test_peer_init(FAR struct test_peer_s *peer,
                           FAR const char * const *responses,
                           size_t nresponses, size_t piece, bool nonblock)
{
  memset(peer, 0, sizeof(*peer));
  peer->responses  = responses;
  peer->nresponses = nresponses;
  peer->piece      = piece;
  peer->nonblock   = nonblock;
}

/****************************************************************************
 * Name: test_context_init
 ****************************************************************************/

static void test_context_init(FAR struct webclient_context *ctx,
                              FAR struct test_peer_s *peer,
                              FAR char *buffer, int buflen)
{
  webclient_set_defaults(ctx);
  ctx->protocol_version    = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
  ctx->url                 = TEST_URL;
  ctx->buffer              = buffer;
  ctx->buflen              = buflen;
  ctx->sink_callback       = test_sink;
  ctx->sink_callback_arg   = peer;
  ctx->header_callback     = test_header;
  ctx->header_callback_arg = peer;
  ctx->tls_ops             = &g_peer_ops;
  ctx->tls_ctx             = peer;
  if (peer->nonblock)
    {
      ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
    }
}

/****************************************************************************
 * Name: test_perform
 ****************************************************************************/

static int test_perform(FAR struct webclient_context *ctx,
                        FAR struct test_peer_s *peer)
{
  unsigned int retries = 0;
  int ret;

  do
    {
      assert_true(++retries < TEST_MAXRETRIES);
      ret = webclient_perform(ctx);
    }
  while (ret == -EAGAIN);

  /* Each connection is closed one time */

  assert_int_equal(peer->ncloses, peer->nconnects);
  return ret;
}

/****************************************************************************
 * Name: test_response
 ****************************************************************************/

static void test_response(FAR const struct test_case_s *test, size_t piece,
                          bool nonblock)
{
  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];
  int ret;

  test_peer_init(&peer, &test->response, 1, piece, nonblock);
  test_context_init(&ctx, &peer, buffer, sizeof(buffer));
  ret = test_perform(&ctx, &peer);

  if (ret != test->ret || ctx.http_status != test->status)
    {
      print_message("piece %zu nonblock %d: %s\n", piece, nonblock,
                    test->response);
    }

  assert_int_equal(ret, test->ret);
  assert_int_equal(ctx.http_status, test->status);
  if (test->body != NULL)
    {
      peer.body[peer.bodylen] = '\0';
      assert_string_equal(peer.body, test->body);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_webclient_request
 ****************************************************************************/

void test_webclient_request(FAR void **state)
{
  static const char * const response = STATUS_OK "\r\n";
  static const char * const headers[] =
    {
      "X-One: 1", "X-Two: 2"
    };

  static const char start[] =
    "POST /dir/file?q=1 HTTP/1.1\r\n"
    "host: host\r\n"
    "X-One: 1\r\n"
    "X-Two: 2\r\n"
    "Content-Length: 9\r\n"
    "Connection: close\r\n"
    "User-Agent: ";

  static const char end[] = "\r\n\r\nsome=body";

  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];
  size_t i;

  for (i = 0; i < 2 * nitems(g_pieces); i++)
    {
      test_peer_init(&peer, &response, 1, g_pieces[i / 2], i & 1);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      ctx.method   = "POST";
      ctx.headers  = headers;
      ctx.nheaders = nitems(headers);
      webclient_set_static_body(&ctx, "some=body", 9);
      assert_int_equal(test_perform(&ctx, &peer), 0);

      assert_true(peer.requestlen > sizeof(start) + sizeof(end));
      assert_memory_equal(peer.request, start, sizeof(start) - 1);
      assert_memory_equal(&peer.request[peer.requestlen - sizeof(end) + 1],
                          end, sizeof(end) - 1);
    }

  /* A request that does not fit in the buffer */

  test_peer_init(&peer, &response, 1, TEST_BUFSIZE, false);
  test_context_init(&ctx, &peer, buffer, 40);
  assert_int_equal(test_perform(&ctx, &peer), -E2BIG);
  assert_int_equal(peer.requestlen, 0);
}

/****************************************************************************
 * Name: test_webclient_response
 ****************************************************************************/

void test_webclient_response(FAR void **state)
{
  size_t i;
  size_t j;

  for (i = 0; i < nitems(g_cases); i++)
    {
      for (j = 0; j < nitems(g_pieces); j++)
        {
          test_response(&g_cases[i], g_pieces[j], false);
          test_response(&g_cases[i], g_pieces[j], true);
        }
    }
}

/****************************************************************************
 * Name: test_webclient_redirect
 ****************************************************************************/

void test_webclient_redirect(FAR void **state)
{
  static const char * const responses[] =
    {
      "HTTP/1.1 302 Found\r\nLocation: ../new?z\r\n"
      "Content-Length: 4\r\n\r\nskip",
      "HTTP/1.1 301 Moved\r\nlocation: https://other/last\r\n\r\n",
      STATUS_OK "Content-Length: 4\r\n\r\nbody"
    };

  static const char * const nolocation = "HTTP/1.1 302 Found\r\n\r\n";
  static const char * const notmodified =
    "HTTP/1.1 304 Not Modified\r\n\r\n";

  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];
  size_t i;

  for (i = 0; i < 2 * nitems(g_pieces); i++)
    {
      test_peer_init(&peer, responses, nitems(responses), g_pieces[i / 2],
                     i & 1);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      assert_int_equal(test_perform(&ctx, &peer), 0);
      assert_int_equal(ctx.http_status, 200);
      assert_int_equal(peer.nconnects, 3);
      assert_int_equal(peer.bodylen, 4);
      assert_memory_equal(peer.body, "body", 4);
      peer.request[peer.requestlen] = '\0';
      assert_non_null(strstr(peer.request, "GET /new?z HTTP/1.1\r\n"));
      assert_non_null(strstr(peer.request,
                             "GET /last HTTP/1.1\r\nhost: other\r\n"));

      test_peer_init(&peer, &nolocation, 1, g_pieces[i / 2], i & 1);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      assert_int_equal(test_perform(&ctx, &peer), -EPROTO);

      test_peer_init(&peer, &notmodified, 1, g_pieces[i / 2], i & 1);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      assert_int_equal(test_perform(&ctx, &peer), 0);
      assert_int_equal(ctx.http_status, 304);
    }
}

/****************************************************************************
 * Name: test_webclient_flags
 ****************************************************************************/

void test_webclient_flags(FAR void **state)
{
  static const char * const responses[] =
    {
      "HTTP/1.1 303 See Other\r\nLocation: /new\r\nContent-Length: 5\r\n"
      "\r\nmoved",
      STATUS_OK "Content-Length: 4\r\n\r\nbody"
    };

  static const char moved[] =
    "HTTP/1.1 303 See Other|Location: /new|Content-Length: 5||";
  static const char last[] = "HTTP/1.1 200 OK|Content-Length: 4||";

  /* Responses without a body, which have the headers of one */

  static const char * const nobody[] =
    {
      STATUS_OK "Content-Length: 4\r\n\r\n",
      STATUS_OK CHUNKED,
      "HTTP/1.1 304 Not Modified\r\nContent-Length: 4\r\n\r\n"
    };

  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];
  char lines[TEST_BUFSIZE];
  size_t i;
  size_t j;

  for (i = 0; i < 2 * nitems(g_pieces); i++)
    {
      /* The redirect is the response */

      test_peer_init(&peer, responses, nitems(responses), g_pieces[i / 2],
                     i & 1);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      ctx.flags |= WEBCLIENT_FLAG_NO_REDIRECT;
      assert_int_equal(test_perform(&ctx, &peer), 0);
      assert_int_equal(ctx.http_status, 303);
      assert_int_equal(peer.nconnects, 1);
      assert_int_equal(peer.nheaders, 2);
      assert_int_equal(peer.bodylen, 5);
      assert_memory_equal(peer.body, "moved", 5);

      /* All the lines of both responses, and another method after the
       * redirect
       */

      test_peer_init(&peer, responses, nitems(responses), g_pieces[i / 2],
                     i & 1);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      webclient_set_static_body(&ctx, "some", 4);
      lines[0] = '\0';
      peer.lines = lines;
      peer.ctx = &ctx;
      ctx.method = "POST";
      ctx.flags |= WEBCLIENT_FLAG_ALL_HEADERS;
      assert_int_equal(test_perform(&ctx, &peer), 0);
      assert_int_equal(ctx.http_status, 200);
      assert_memory_equal(lines, moved, sizeof(moved) - 1);
      assert_string_equal(&lines[sizeof(moved) - 1], last);
      peer.request[peer.requestlen] = '\0';
      assert_non_null(strstr(peer.request, "POST /dir/file?q=1 HTTP/1.1"));
      assert_non_null(strstr(peer.request, "\r\n\r\nsomeGET /new HTTP/1.1"));
      assert_memory_equal(&peer.request[peer.requestlen - 4], "\r\n\r\n",
                          4);

      for (j = 0; j < nitems(nobody); j++)
        {
          test_peer_init(&peer, &nobody[j], 1, g_pieces[i / 2], i & 1);
          test_context_init(&ctx, &peer, buffer, sizeof(buffer));
          ctx.method = j < 2 ? "HEAD" : "GET";
          assert_int_equal(test_perform(&ctx, &peer), 0);
          assert_int_equal(peer.nheaders, 1);
          assert_int_equal(peer.bodylen, 0);
        }
    }
}

/****************************************************************************
 * Name: test_webclient_longline
 *
 * Description:
 *   Lines longer than CONFIG_WEBCLIENT_MAXHTTPLINE, in each place where the
 *   server can send a line.
 *
 ****************************************************************************/

void test_webclient_longline(FAR void **state)
{
  static const struct test_line_s tests[] =
    {
      TEST_CASE("HTTP/1.1 200 ", "\r\n\r\n", -E2BIG, 0),
      TEST_CASE("HTTP/1.1 200 ", "",
                TEST_RESULT(-ECONNABORTED, -E2BIG), 0),
      TEST_CASE(STATUS_OK "X-Long: ", "\r\n\r\nx", 0, 1),
      TEST_CASE(STATUS_OK "Location: https://a/", "\r\n\r\nx",
                TEST_RESULT(0, -E2BIG), 1),
      TEST_CASE(STATUS_OK CHUNKED "1;", "\r\nx\r\n0\r\n\r\n", 0, 0),
      TEST_CASE(STATUS_OK CHUNKED "1\r\nx", "\r\n0\r\n\r\n", -EPROTO, 0),
      TEST_CASE(STATUS_OK CHUNKED "1\r\nx\r\n0\r\nX-Long: ", "\r\n\r\n", 0,
                0),
    };

  static const size_t lengths[] =
    {
      CONFIG_WEBCLIENT_MAXHTTPLINE,
      CONFIG_WEBCLIENT_MAXHTTPLINE + 1,
      20 * CONFIG_WEBCLIENT_MAXHTTPLINE
    };

  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];
  FAR char *response;
  size_t startlen;
  size_t i;
  size_t j;
  int ret;

  for (i = 0; i < nitems(tests); i++)
    {
      for (j = 0; j < 2 * nitems(lengths) * nitems(g_pieces); j++)
        {
          size_t len   = lengths[j / 2 % nitems(lengths)];
          size_t piece = g_pieces[j / 2 / nitems(lengths)];

          startlen = strlen(tests[i].start);
          response = malloc(startlen + len + strlen(tests[i].end) + 1);
          assert_non_null(response);
          memcpy(response, tests[i].start, startlen);
          memset(&response[startlen], 'a', len);
          strcpy(&response[startlen + len], tests[i].end);

          test_peer_init(&peer, (FAR const char * const *)&response, 1,
                         piece, j & 1);
          test_context_init(&ctx, &peer, buffer, sizeof(buffer));
          ret = test_perform(&ctx, &peer);
          free(response);

          if (ret != tests[i].ret)
            {
              print_message("test %zu length %zu piece %zu\n", i, len,
                            piece);
            }

          assert_int_equal(ret, tests[i].ret);
          assert_int_equal(peer.ntruncated, tests[i].ntruncated);
        }
    }
}

/****************************************************************************
 * Name: test_webclient_sink_error
 ****************************************************************************/

void test_webclient_sink_error(FAR void **state)
{
  static const char * const response = STATUS_OK "\r\nhello";

  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];

  test_peer_init(&peer, &response, 1, 1, false);
  test_context_init(&ctx, &peer, buffer, sizeof(buffer));
  peer.sink_ret = -ENOSPC;
  assert_int_equal(test_perform(&ctx, &peer), -ENOSPC);
  assert_int_equal(peer.bodylen, 1);
}

/****************************************************************************
 * Name: test_webclient_host
 *
 * Description:
 *   The host header has the port, except the default one of the scheme.
 *
 ****************************************************************************/

void test_webclient_host(FAR void **state)
{
  static const char * const response = STATUS_OK "\r\n";

  struct webclient_context ctx;
  struct test_peer_s peer;
  char buffer[TEST_BUFSIZE];

  test_peer_init(&peer, &response, 1, TEST_BUFSIZE, false);
  test_context_init(&ctx, &peer, buffer, sizeof(buffer));
  ctx.url   = "https://host:8443/";
  peer.port = "8443";
  assert_int_equal(test_perform(&ctx, &peer), 0);
  assert_non_null(strstr(peer.request, "\r\nhost: host:8443\r\n"));

  test_peer_init(&peer, &response, 1, TEST_BUFSIZE, false);
  test_context_init(&ctx, &peer, buffer, sizeof(buffer));
  ctx.url   = "https://host:80/";
  peer.port = "80";
  assert_int_equal(test_perform(&ctx, &peer), 0);
  assert_non_null(strstr(peer.request, "\r\nhost: host:80\r\n"));

  test_peer_init(&peer, &response, 1, TEST_BUFSIZE, false);
  test_context_init(&ctx, &peer, buffer, sizeof(buffer));
  ctx.url = "https://host:443/";
  assert_int_equal(test_perform(&ctx, &peer), 0);
  assert_non_null(strstr(peer.request, "\r\nhost: host\r\n"));
}

/****************************************************************************
 * Name: test_webclient_proxy
 *
 * Description:
 *   The first request that a proxy receives, for http and for https.
 *
 ****************************************************************************/

void test_webclient_proxy(FAR void **state)
{
  static const struct test_first_s tests[] =
    {
      TEST_CASE("http://host/file", "GET http://host:80/file HTTP/1.1\r\n"
                "host: host\r\n"),
      TEST_CASE("http://host:81/file",
                "GET http://host:81/file HTTP/1.1\r\nhost: host:81\r\n"),
      TEST_CASE("https://host/file",
                "CONNECT host:443 HTTP/1.1\r\nhost: host:443\r\n"),
    };

  struct webclient_context ctx;
  struct test_proxy_s proxy;
  struct test_peer_s peer;
  struct sockaddr_in addr;
  char buffer[TEST_BUFSIZE];
  char url[sizeof("http://127.0.0.1:65535")];
  socklen_t addrlen;
  pthread_t thread;
  size_t i;

  for (i = 0; i < nitems(tests); i++)
    {
      memset(&proxy, 0, sizeof(proxy));
      memset(&addr, 0, sizeof(addr));
      addr.sin_family      = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      addrlen              = sizeof(addr);

      proxy.sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
      assert_true(proxy.sd >= 0);
      assert_int_equal(bind(proxy.sd, (FAR struct sockaddr *)&addr,
                            sizeof(addr)), 0);
      assert_int_equal(listen(proxy.sd, 1), 0);
      assert_int_equal(getsockname(proxy.sd, (FAR struct sockaddr *)&addr,
                                   &addrlen), 0);
      assert_int_equal(pthread_create(&thread, NULL, test_proxy_thread,
                                      &proxy), 0);

      snprintf(url, sizeof(url), "http://127.0.0.1:%u",
               ntohs(addr.sin_port));
      test_peer_init(&peer, NULL, 0, 0, false);
      test_context_init(&ctx, &peer, buffer, sizeof(buffer));
      ctx.url   = tests[i].url;
      ctx.proxy = url;

      /* The proxy refuses the requests.  Only a tunnel needs a success. */

      webclient_perform(&ctx);
      pthread_join(thread, NULL);
      close(proxy.sd);

      assert_int_equal(ctx.http_status, i < 2 ? 403 : 0);
      assert_memory_equal(proxy.request, tests[i].request,
                          strlen(tests[i].request));
    }
}
