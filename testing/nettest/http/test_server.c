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

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_page[] =
{
  'p', 'a', 'g', 'e'
};

static char g_large[20000];
static int g_events[4];

static const struct http_resource_s g_resources[] =
{
  HTTP_STATIC("/", g_page, "text/html", NULL),
  HTTP_STATIC("/a b.js", g_page, "text/javascript", "gzip"),
  HTTP_STATIC("/large", g_large, NULL, NULL),
  HTTP_DYNAMIC("/echo", HTTP_POST | HTTP_PUT, test_echo, NULL),
  HTTP_DYNAMIC("/stream", HTTP_GET, test_stream, "part "),
  HTTP_DYNAMIC("/refuse/*", HTTP_GET | HTTP_POST, test_refuse, NULL),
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
  int status = atoi(req->path + sizeof("/refuse/") - 1);

  g_events[event]++;
  return status != 0 ? status : -EIO;
}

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
                    g_events[HTTP_EVENT_FINAL]) > 0);
}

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
