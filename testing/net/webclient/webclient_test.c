/****************************************************************************
 * apps/testing/net/webclient/webclient_test.c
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
#include <sys/un.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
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

#define WCT_OK     "HTTP/1.1 200 OK\r\n"
#define WCT_HELLO  WCT_OK "Content-Length: 5\r\n\r\nhello"
#define WCT_AGENT  "User-Agent: " CONFIG_NSH_WGET_USERAGENT "\r\n\r\n"

/* A buffer that is large enough for all requests */

#define WCT_BUFLEN \
  (CONFIG_WEBCLIENT_MAXHOSTNAME + CONFIG_WEBCLIENT_MAXFILENAME + 512)

/* A value that is longer than a line can be */

#define WCT_TOOLONG (CONFIG_WEBCLIENT_MAXHTTPLINE + 4000)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct wct_url_s
{
  FAR const char *url;
  int ret;                    /* The result, or 0 */
  FAR const char *last;       /* HOST:PORT METHOD PATH */
};

struct wct_state_s
{
  struct wct_script_s script;
  struct webclient_context ctx;
  struct wct_server_s server;
  char buffer[WCT_BUFLEN];
  char url[128];
  char text[5 * CONFIG_WEBCLIENT_MAXHTTPLINE + 16384];
};

/* A request body that is given in parts */

struct wct_upload_s
{
  /* If this is set, each second call returns -EAGAIN */

  FAR struct wct_script_s *later;
  FAR const char *data;
  size_t offset;
  size_t part;                /* Bytes for each call */
  bool pointer;               /* Give a pointer, and do not copy */
  int error;                  /* A negated errno at the end of data */
  int ncalls;
};

/* An application that says -EAGAIN to each second call */

struct wct_later_s
{
  FAR struct wct_script_s *script;
  bool again;
  bool swap;                  /* And gives another buffer, which is wrong */
  int ncalls;
  char line[2][64];           /* What the last two calls got */
};

/* An application that gets the complete header, and changes the request
 * after a redirection
 */

struct wct_change_s
{
  FAR struct webclient_context *ctx;
  FAR struct wct_script_s *script;
  webclient_header_callback_t next;
  unsigned int status;        /* The one of the last status line */

  /* What the callback does, once: at this line, or never if it is NULL */

  FAR const char *at;
  int ret;                    /* The result */
  FAR const char *method;
  unsigned int nheaders;
  size_t bodylen;
  FAR void *tls_ctx;
};

/* The request that it wants after the redirection */

struct wct_second_s
{
  FAR const char *method;
  unsigned int nheaders;
  size_t bodylen;
  FAR const char *length;     /* NULL: no Content-Length */
};

/* What the server does after a signal has interrupted connect() */

enum wct_signal_e
{
  WCT_SIGNAL_ACCEPT,
  WCT_SIGNAL_REFUSE,
  WCT_SIGNAL_SILENT
};

struct wct_signal_s
{
  enum wct_signal_e what;
  int listenfd;
  pthread_t client;           /* The thread that connects */
};

struct wct_proxy_s
{
  FAR const struct wct_answer_s *answers;
  int nanswers;
  int init;                   /* The result of the TLS layer */
  int ret;                    /* The result of webclient_perform() */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct wct_answer_s g_hello[] =
{
  WCT_ANSWER(WCT_HELLO)
};

/* The scheme has no case (RFC 3986 3.1), a '?' ends the name (3.2), and a
 * port has only digits (3.2.3).  A user name is an error (RFC 9110 4.2.4),
 * and the fragment is not sent (4.2.5).  A request line has no place for a
 * space and for control characters (RFC 9112 3.2).
 */

static const struct wct_url_s g_urls[] =
{
  { "https://a.test/", 0, "a.test:443 GET /" },
  { "https://a.test", 0, "a.test:443 GET /" },
  { "https://a.test/x/y?z=1&w=/", 0, "a.test:443 GET /x/y?z=1&w=/" },
  { "https://a.test:8443/x", 0, "a.test:8443 GET /x" },
  { "https://a.test:8443", 0, "a.test:8443 GET /" },
  { "https://a.test:/x", 0, "a.test:443 GET /x" },
  { "https://a.test///x", 0, "a.test:443 GET ///x" },
  { "https://a.test//b", 0, "a.test:443 GET //b" },
  { "https://10.0.0.1/x%20y", 0, "10.0.0.1:443 GET /x%20y" },
  { "https://a.test/\303\251", 0, "a.test:443 GET /\303\251" },
  { "https://a.test/x\177", -EINVAL, NULL },
  { "", -EINVAL, NULL },
  { "a.test/x", -EINVAL, NULL },
  { "https:/a.test/x", -EINVAL, NULL },
  { "ftp://a.test/x", -ENOTSUP, NULL },
  { "gopher://a.test/x", -ENOTSUP, NULL },
  { "file://a.test/x", -ENOTSUP, NULL },
  { "htt://a.test/x", -ENOTSUP, NULL },
  { "httpx://a.test/x", -ENOTSUP, NULL },
  { "httpsx://a.test/x", -ENOTSUP, NULL },
  { "schemes://a.test/x", -E2BIG, NULL },
  { "longscheme://a.test/x", -E2BIG, NULL },
  { "HTTPS://a.test/", 0, "a.test:443 GET /" },
  { "https://a.test/x#y", 0, "a.test:443 GET /x" },
  { "https://a.test#y", 0, "a.test:443 GET /" },
  { "https://a.test?x=1", 0, "a.test:443 GET /?x=1" },
  { "https://a.test:65535/", 0, "a.test:65535 GET /" },
  { "https://a.test:65536/", -EINVAL, NULL },
  { "https://a.test:0443/", 0, "a.test:443 GET /" },
  { "https://a.test:0/", -EINVAL, NULL },
  { "https://a.test:00000", -EINVAL, NULL },
  { "https://a.test:80x/y", -EINVAL, NULL },
  { "https://user:pw@a.test/x", -EINVAL, NULL },
  { "https://a.test/x@y", 0, "a.test:443 GET /x@y" },
  { "https://a.test/x y", 0, "a.test:443 GET /x%20y" },
  { "https://a test/x", -EINVAL, NULL },
  { "https://a.test/x\r\nX-Test: 1", -EINVAL, NULL },
};

/* What a proxy answers to CONNECT, and the result */

static const struct wct_answer_s g_proxy_good[] =
{
  WCT_ANSWER_END("HTTP/1.1 200 Connection established\r\n"
                 "Via: p\r\n\r\n", WCT_SAME_CONNECTION),
  WCT_ANSWER(WCT_HELLO)
};

static const struct wct_answer_s g_proxy_password[] =
{
  WCT_ANSWER("HTTP/1.1 407 Proxy Authentication Required\r\n\r\nno")
};

static const struct wct_answer_s g_proxy_broken[] =
{
  WCT_ANSWER("HTTP/1.1 502 Bad Gateway\r\n\r\nno")
};

static const struct wct_answer_s g_proxy_nothing[] =
{
  WCT_ANSWER("")
};

static const struct wct_proxy_s g_proxies[] =
{
  { g_proxy_good, 2, 0, 0 },
  { g_proxy_password, 1, 0, -EPERM },
  { g_proxy_broken, 1, 0, -EIO },
  { g_proxy_nothing, 1, 0, -ECONNABORTED },
  { g_proxy_good, 2, -EACCES, -EACCES },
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
 *
 * Description:
 *   Prepare a request over a scripted connection.
 *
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
 * Name: wct_begin_net
 *
 * Description:
 *   Prepare a request to a new server on 127.0.0.1.
 *
 ****************************************************************************/

static FAR struct webclient_context *
wct_begin_net(FAR struct wct_state_s *s,
              FAR const struct wct_answer_s *answers, int nanswers)
{
  wct_begin(s, NULL, 0, s->url);
  s->ctx.tls_ops = NULL;
  wct_server_start(&s->server, answers, nanswers);
  snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u/x", s->server.port);
  return &s->ctx;
}

/****************************************************************************
 * Name: wct_upload
 ****************************************************************************/

static int wct_upload(FAR void *buffer, FAR size_t *sizep,
                      FAR const void * FAR *datap, size_t reqsize,
                      FAR void *arg)
{
  FAR struct wct_upload_s *upload = arg;
  size_t left = strlen(upload->data) - upload->offset;
  size_t len = upload->part;

  upload->ncalls++;
  assert_true(*sizep <= reqsize);
  if (upload->later != NULL && upload->ncalls % 2 == 1)
    {
      upload->later->in_callback = true;
      return -EAGAIN;
    }

  if (left == 0)
    {
      return upload->error != 0 ? upload->error : -EIO;
    }

  if (len > left)
    {
      len = left;
    }

  if (upload->pointer)
    {
      if (len > reqsize)
        {
          len = reqsize;
        }

      *datap = upload->data + upload->offset;
    }
  else
    {
      if (len > *sizep)
        {
          len = *sizep;
        }

      memcpy(buffer, upload->data + upload->offset, len);
    }

  upload->offset += len;
  *sizep = len;
  return 0;
}

/****************************************************************************
 * Name: wct_stop_header and wct_stop_sink
 *
 * Description:
 *   Callbacks of an application that does not want the rest.
 *
 ****************************************************************************/

static int wct_stop_header(FAR const char *line, bool truncated,
                           FAR void *arg)
{
  return strncmp(line, "X-Stop", 6) == 0 ? -ECANCELED : 0;
}

static int wct_stop_sink(FAR char **buffer, int offset, int datend,
                         FAR int *buflen, FAR void *arg)
{
  return -ENOSPC;
}

/****************************************************************************
 * Name: wct_change_header
 ****************************************************************************/

static int wct_change_header(FAR const char *line, bool truncated,
                             FAR void *arg)
{
  FAR struct wct_change_s *change = arg;
  FAR struct webclient_context *ctx = change->ctx;

  if (strncmp(line, "HTTP/1.", 7) == 0)
    {
      change->status = atoi(line + 9);
    }

  /* The status is already valid */

  assert_int_equal(ctx->http_status, change->status);
  change->next(line, truncated, change->script);
  if (change->at == NULL || strcmp(line, change->at) != 0)
    {
      return 0;
    }

  change->at    = NULL;
  ctx->method   = change->method;
  ctx->nheaders = change->nheaders;
  ctx->bodylen  = change->bodylen;
  ctx->tls_ctx  = change->tls_ctx;
  return change->ret;
}

/****************************************************************************
 * Name: wct_begin_change
 *
 * Description:
 *   Prepare a request with WEBCLIENT_FLAG_ALL_HEADERS and with the callback
 *   wct_change_header(), which changes nothing yet.
 *
 ****************************************************************************/

static FAR struct webclient_context *
wct_begin_change(FAR struct wct_state_s *s, FAR struct wct_change_s *change,
                 FAR const struct wct_answer_s *answers, int nanswers,
                 bool nonblock)
{
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, answers, nanswers, NULL);
  s->script.nonblock = nonblock;
  s->script.piece    = nonblock;
  wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));

  memset(change, 0, sizeof(*change));
  change->ctx     = ctx;
  change->script  = &s->script;
  change->next    = ctx->header_callback;
  change->method  = ctx->method;
  change->tls_ctx = ctx->tls_ctx;

  ctx->url                 = "https://a.test/";
  ctx->flags              |= WEBCLIENT_FLAG_ALL_HEADERS;
  ctx->header_callback     = wct_change_header;
  ctx->header_callback_arg = change;
  return ctx;
}

/****************************************************************************
 * Name: wct_positive_header
 ****************************************************************************/

static int wct_positive_header(FAR const char *line, bool truncated,
                               FAR void *arg)
{
  FAR struct wct_script_s *script = arg;

  script->nheaders++;
  strlcat(script->headers, line, sizeof(script->headers));
  strlcat(script->headers, "\n", sizeof(script->headers));
  return 1;
}

/****************************************************************************
 * Name: wct_later_header and wct_later_sink
 *
 * Description:
 *   Callbacks of an application that cannot take the data at the first time
 *
 ****************************************************************************/

static int wct_later_header(FAR const char *line, bool truncated,
                            FAR void *arg)
{
  FAR struct wct_later_s *later = arg;

  later->ncalls++;
  strlcpy(later->line[later->again], line, sizeof(later->line[0]));
  later->again = !later->again;
  later->script->in_callback = later->again;
  return later->again ? -EAGAIN : 0;
}

static int wct_later_sink(FAR char **buffer, int offset, int datend,
                          FAR int *buflen, FAR void *arg)
{
  FAR struct wct_later_s *later = arg;

  later->ncalls++;
  later->again = !later->again;
  if (later->again)
    {
      if (later->swap)
        {
          *buffer = later->line[0];
          *buflen = sizeof(later->line[0]);
        }

      later->script->in_callback = true;
      return -EAGAIN;
    }

  return wct_sink(buffer, offset, datend, buflen, later->script);
}

/****************************************************************************
 * Name: wct_old_sink
 ****************************************************************************/

static void wct_old_sink(FAR char **buffer, int offset, int datend,
                         FAR int *buflen, FAR void *arg)
{
  wct_sink(buffer, offset, datend, buflen, arg);
}

/****************************************************************************
 * Name: wct_swap_sink
 *
 * Description:
 *   Take the buffer with the data and give another one.
 *
 ****************************************************************************/

static int wct_swap_sink(FAR char **buffer, int offset, int datend,
                         FAR int *buflen, FAR void *arg)
{
  static char other[64];

  wct_sink(buffer, offset, datend, buflen, arg);
  *buffer = other;
  *buflen = sizeof(other);
  return 0;
}

/****************************************************************************
 * Name: wct_move_sink
 *
 * Description:
 *   Give another buffer with the same size.
 *
 ****************************************************************************/

static int wct_move_sink(FAR char **buffer, int offset, int datend,
                         FAR int *buflen, FAR void *arg)
{
  static char other[WCT_BUFLEN];

  wct_sink(buffer, offset, datend, buflen, arg);
  *buffer = other;
  return 0;
}

/****************************************************************************
 * Name: wct_shrink_sink
 *
 * Description:
 *   Keep the buffer, but change its size.
 *
 ****************************************************************************/

static int wct_shrink_sink(FAR char **buffer, int offset, int datend,
                           FAR int *buflen, FAR void *arg)
{
  wct_sink(buffer, offset, datend, buflen, arg);
  *buflen -= 1;
  return 0;
}

/****************************************************************************
 * Name: wct_no_buffer_sink
 *
 * Description:
 *   Give no buffer: 0 is without an address, and else the size is one less
 *   than this number.
 *
 ****************************************************************************/

static int wct_no_buffer_sink(FAR char **buffer, int offset, int datend,
                              FAR int *buflen, FAR void *arg)
{
  int which = *(FAR int *)arg;

  if (which == 0)
    {
      *buffer = NULL;
    }
  else
    {
      *buflen = which - 1;
    }

  return 0;
}

/****************************************************************************
 * Name: test_case
 *
 * Description:
 *   One line of the tables
 *
 ****************************************************************************/

static void test_case(FAR void **state)
{
  wct_test_case(*state);
}

/****************************************************************************
 * Name: test_request_get
 ****************************************************************************/

static void test_request_get(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  static const char *headers[] =
  {
    "Accept: */*",
    "X-Test: 1"
  };

  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.request,
                      "GET /x HTTP/1.1\r\n"
                      "host: a.test\r\n"
                      "Connection: close\r\n"
                      WCT_AGENT);

  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  ctx->headers  = headers;
  ctx->nheaders = nitems(headers);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.request,
                      "GET /x HTTP/1.0\r\n"
                      "host: a.test\r\n"
                      "Accept: */*\r\n"
                      "X-Test: 1\r\n"
                      WCT_AGENT);

  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->protocol_version = 7;
  assert_int_equal(wct_perform(ctx, &s->script), -EINVAL);
}

/****************************************************************************
 * Name: test_request_host_port
 *
 * Description:
 *   The Host header has the port if it is not the default one (RFC 9110
 *   7.2).
 *
 ****************************************************************************/

static void test_request_host_port(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, g_hello, 1, "https://a.test:8443/x");
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_non_null(strstr(s->script.request, "\r\nhost: a.test:8443\r\n"));

  /* The default port of the scheme is not there */

  ctx = wct_begin(s, g_hello, 1, "https://a.test:443/x");
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_non_null(strstr(s->script.request, "\r\nhost: a.test\r\n"));

  ctx = wct_begin(s, g_hello, 1, "https://a.test:80/x");
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_non_null(strstr(s->script.request, "\r\nhost: a.test:80\r\n"));
}

/****************************************************************************
 * Name: test_request_post
 ****************************************************************************/

static void test_request_post(FAR void **state)
{
  static const char * const methods[] =
  {
    "POST", "PUT", "PATCH", "GET", "DELETE"
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR const char *header = "Content-Length: 0";
  FAR const char *headers[2];
  FAR const char *found;
  int i;

  WCT_NEEDS_UPLOAD();
  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->method = "POST";
  webclient_set_static_body(ctx, "a=1&b=2", 7);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.request,
                      "POST /x HTTP/1.1\r\n"
                      "host: a.test\r\n"
                      "Content-Length: 7\r\n"
                      "Connection: close\r\n"
                      WCT_AGENT
                      "a=1&b=2");

  /* The smallest body, with a method that does not need a length */

  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->method = "DELETE";
  webclient_set_static_body(ctx, "a", 1);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_non_null(strstr(s->script.request, "\r\nContent-Length: 1\r\n"));

  /* Without a body the length is 0, but only for some methods (RFC 9110
   * 8.6), and not if the application has a header for it
   */

  for (i = 0; i < nitems(methods); i++)
    {
      ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
      ctx->method = methods[i];
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(strstr(s->script.request,
                              "\r\nContent-Length: 0\r\n") != NULL, i < 3);
      assert_int_equal(strstr(s->script.request, "Length") != NULL, i < 3);

      ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
      ctx->method   = methods[i];
      ctx->headers  = &header;
      ctx->nheaders = 1;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      found = strstr(s->script.request, header);
      assert_non_null(found);
      assert_null(strstr(found + 1, header));
    }

  header = "transfer-encoding: chunked";
  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  headers[0]    = "X-Test: 1";
  headers[1]    = header;
  ctx->method   = "POST";
  ctx->headers  = headers;
  ctx->nheaders = 2;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_null(strstr(s->script.request, "Content-Length"));
}

/****************************************************************************
 * Name: test_request_body
 *
 * Description:
 *   A body in all sizes of parts, as a copy and as a pointer, and with a
 *   connection that takes only some bytes of it.
 *
 ****************************************************************************/

static void test_request_body(FAR void **state)
{
  static const char data[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_upload_s upload;
  FAR const char *body;
  size_t part;
  char large[601];
  int i;

  WCT_NEEDS_UPLOAD();
  for (part = 1; part <= sizeof(data); part++)
    {
      for (i = 0; i < 8; i++)
        {
          memset(&upload, 0, sizeof(upload));
          upload.data    = data;
          upload.part    = part;
          upload.pointer = (i & 1) != 0;

          wct_begin(s, g_hello, 1, NULL);
          s->script.sendpiece = (i & 2) != 0 ? 5 : 0;
          s->script.nonblock  = (i & 4) != 0;
          ctx = &s->ctx;
          wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
          ctx->url               = "https://a.test/x";
          ctx->method            = "PUT";
          ctx->body_callback     = wct_upload;
          ctx->body_callback_arg = &upload;
          ctx->bodylen           = strlen(data);
          assert_int_equal(wct_perform(ctx, &s->script), 0);

          body = strstr(s->script.request, "\r\n\r\n");
          assert_non_null(body);
          assert_string_equal(body + 4, data);
          assert_string_equal(s->script.body, "hello");
        }
    }

  /* The body is larger than the buffer */

  memset(s->text, 'x', sizeof(s->text) - 1);
  memset(&upload, 0, sizeof(upload));
  upload.data = s->text;
  upload.part = sizeof(s->text);
  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->method            = "PUT";
  ctx->body_callback     = wct_upload;
  ctx->body_callback_arg = &upload;
  ctx->bodylen           = strlen(s->text);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(upload.offset, strlen(s->text));
  assert_int_equal(upload.ncalls, (strlen(s->text) + WCT_BUFLEN - 1) /
                                  WCT_BUFLEN);

  /* The same with a static body */

  for (i = 0; i < 2 * (sizeof(large) - 1); i++)
    {
      large[i / 2] = 'a' + i / 2 / 7 % 26;
    }

  large[sizeof(large) - 1] = '\0';
  for (i = 0; i < 2; i++)
    {
      wct_begin(s, g_hello, 1, NULL);
      s->script.sendpiece = i * 5;
      s->script.nonblock  = i != 0;
      ctx = &s->ctx;
      wct_prepare(ctx, &s->script, s->buffer, strlen(WCT_AGENT) + 100);
      ctx->url    = "https://a.test/x";
      ctx->method = "PUT";
      webclient_set_static_body(ctx, large, strlen(large));
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      body = strstr(s->script.request, "\r\n\r\n");
      assert_non_null(body);
      assert_string_equal(body + 4, large);
    }

  /* The application cannot give the rest */

  memset(&upload, 0, sizeof(upload));
  upload.data  = data;
  upload.part  = 10;
  upload.error = -ENODATA;
  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->method            = "PUT";
  ctx->body_callback     = wct_upload;
  ctx->body_callback_arg = &upload;
  ctx->bodylen           = strlen(data) + 1;
  assert_int_equal(wct_perform(ctx, &s->script), -ENODATA);
}

/****************************************************************************
 * Name: test_request_too_long
 *
 * Description:
 *   Each buffer that is too small for the request
 *
 ****************************************************************************/

static void test_request_too_long(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR const char *header = "X-Test: 1";
  FAR char *buffer;
  size_t need;
  size_t i;

  ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
  ctx->headers  = &header;
  ctx->nheaders = 1;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  need = s->script.requestlen + 1;

  for (i = 0; i <= need; i++)
    {
      buffer = malloc(i + (i == 0));
      assert_non_null(buffer);
      ctx = wct_begin(s, g_hello, 1, "https://a.test/x");
      ctx->buffer   = buffer;
      ctx->buflen   = i;
      ctx->headers  = &header;
      ctx->nheaders = 1;
      assert_int_equal(wct_perform(ctx, &s->script),
                       i < need ? -E2BIG : 0);
      assert_int_equal(s->script.requestlen, i < need ? 0 : need - 1);
      free(buffer);
    }

  /* Without a buffer there is not even a connection */

  for (i = 0; i < 4; i++)
    {
      ctx = wct_begin(s, g_hello, 1,
                      i < 2 ? "https://a.test/" : "https://a.test/x");
      ctx->flags |= (i & 1) != 0 ? WCT_NON_BLOCKING : 0;
      ctx->buflen = i / 2;
      assert_int_equal(wct_perform(ctx, &s->script), -E2BIG);
      assert_int_equal(s->script.nconnect, 0);
    }

  /* If the path alone is too long, there is none either */

  for (i = 0; i < 4; i++)
    {
      ctx = wct_begin(s, g_hello, 1, "https://a.test/12345678");
      ctx->flags |= (i & 1) != 0 ? WCT_NON_BLOCKING : 0;
      ctx->buflen = 8 + i / 2;
      assert_int_equal(wct_perform(ctx, &s->script), -E2BIG);
      assert_int_equal(s->script.nconnect, i / 2);
    }
}

/****************************************************************************
 * Name: test_urls
 ****************************************************************************/

static void test_urls(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  int i;

  for (i = 0; i < nitems(g_urls); i++)
    {
      FAR const struct wct_url_s *u = &g_urls[i];
      FAR struct webclient_context *ctx = wct_begin(s, g_hello, 1, u->url);
      int ret = wct_perform(ctx, &s->script);

      if (ret == 0)
        {
          FAR char *end = strstr(s->script.request, " HTTP/1.1\r\n");

          assert_non_null(end);
          *end = '\0';
          strlcat(s->script.last, " ", sizeof(s->script.last));
          strlcat(s->script.last, s->script.request,
                  sizeof(s->script.last));
        }

      if (ret != u->ret ||
          (ret == 0 && strcmp(s->script.last, u->last) != 0))
        {
          print_message("%s: %d, %s\n", u->url, ret, s->script.last);
          fail();
        }
    }
}

/****************************************************************************
 * Name: test_url_in_buffer
 *
 * Description:
 *   The URL can be in the buffer of the request: at the begin, in the
 *   middle, and at the end.  The limit of the path is the same.
 *
 ****************************************************************************/

static void test_url_in_buffer(FAR void **state)
{
  static const char * const urls[] =
  {
    "https://a.test:443/dir/x?y z=1#f", "https://a.test"
  };

  static const char * const paths[][2] =
  {
    {
      "GET /dir/x?y%20z=1 HTTP/1.1\r\n", "GET /dir/w HTTP/1.1\r\n"
    },
    {
      "GET / HTTP/1.1\r\n", "GET /w HTTP/1.1\r\n"
    }
  };

  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: w\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
  size_t size;
  int i;

  WCT_NEEDS_TLS();
  for (i = 0; i < 24; i++)
    {
      bool redirect = (i & 1) != 0 && WCT_MAX_REDIRECT > 0;
      int url = (i >> 2) & 1;

      size = strlen(urls[url]) + 1;
      wct_script_init(&s->script, redirect ? answers : g_hello,
                      redirect ? 2 : 1);
      s->script.nonblock = (i & 2) != 0;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      ctx->url = memcpy(s->buffer + (sizeof(s->buffer) - size) / 2 * (i / 8),
                        urls[url], size);
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_string_equal(s->script.last, "a.test:443");
      assert_int_equal(strncmp(s->script.request, paths[url][redirect],
                               strlen(paths[url][redirect])), 0);
      assert_string_equal(s->script.body, "hello");
    }

  for (i = 0; i < 2; i++)
    {
      size = CONFIG_WEBCLIENT_MAXFILENAME - 1 + i;
      wct_begin(s, g_hello, 1, NULL);
      strlcpy(s->buffer, "https://a.test/", sizeof(s->buffer));
      memset(s->buffer + 15, 'p', size - 1);
      s->buffer[14 + size] = '\0';
      ctx->url = s->buffer;
      assert_int_equal(wct_perform(ctx, &s->script), i == 0 ? 0 : -E2BIG);
      if (i == 0)
        {
          assert_int_equal(strcspn(s->script.request + 4, " "), size);
        }
    }
}

/****************************************************************************
 * Name: test_url_lengths
 *
 * Description:
 *   The limits of the name and of the path, also in a redirection
 *
 ****************************************************************************/

static void test_url_lengths(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  struct wct_answer_s answers[2];
  FAR struct webclient_context *ctx;
  size_t len;
  bool fits;
  int host;
  int path;
  int i;

  for (i = 0; i < 8; i++)
    {
      FAR char *url = s->text;
      bool redirect = (i & 4) != 0 && WCT_MAX_REDIRECT > 0;

      /* One less than the size is the longest */

      host = CONFIG_WEBCLIENT_MAXHOSTNAME - ((i & 1) != 0 ? 0 : 1);
      path = CONFIG_WEBCLIENT_MAXFILENAME - ((i & 2) != 0 ? 0 : 1);

      strlcpy(url, "HTTP/1.1 302 Found\r\nLocation: ", 64);
      if (redirect)
        {
          url += strlen(url);
        }

      strlcpy(url, "https://", 16);
      memset(url + 8, 'h', host);
      url[8 + host] = '/';
      memset(url + 9 + host, 'p', path - 1);
      strlcpy(url + 8 + host + path, redirect ? "\r\n\r\n" : "", 8);

      answers[0].data = s->text;
      answers[0].len  = strlen(s->text);
      answers[0].end  = 0;
      answers[1]      = g_hello[0];
      ctx = wct_begin(s, redirect ? answers : g_hello, redirect ? 2 : 1,
                      redirect ? "https://a.test/" : url);

      /* A redirection also needs a line that is long enough */

      fits = (i & 3) == 0 &&
             (!redirect || host + path + 20 <= CONFIG_WEBCLIENT_MAXHTTPLINE);
      assert_int_equal(wct_perform(ctx, &s->script), fits ? 0 : -E2BIG);
      if (fits)
        {
          assert_int_equal(strlen(s->script.last), host + 4);
          assert_int_equal(strcspn(s->script.request + 4, " "), path);
        }
    }

  /* A relative path: the '/' before it is from the URL of the request */

  for (i = 0; i < 2 && WCT_MAX_REDIRECT > 0; i++)
    {
      path = CONFIG_WEBCLIENT_MAXFILENAME - 1 + i;
      strlcpy(s->text, "HTTP/1.1 302 Found\r\nLocation: ", 64);
      len = strlen(s->text);
      memset(s->text + len, 'p', path - 1);
      strlcpy(s->text + len + path - 1, "\r\n\r\n", 8);

      answers[0].data = s->text;
      answers[0].len  = strlen(s->text);
      ctx = wct_begin(s, answers, 2, "https://a.test/x");
      fits = i == 0 && path + 11 <= CONFIG_WEBCLIENT_MAXHTTPLINE;
      assert_int_equal(wct_perform(ctx, &s->script), fits ? 0 : -E2BIG);
      if (fits)
        {
          assert_int_equal(strcspn(s->script.request + 4, " "), path);
        }
    }
}

/****************************************************************************
 * Name: test_line_lengths
 *
 * Description:
 *   Lines around the limit.  The library keeps the begin of a header line
 *   that is too long, and only needs all of it when it uses its value.
 *
 ****************************************************************************/

static void test_line_lengths(FAR void **state)
{
  static const char * const names[] =
  {
    "X-Test: ", "Location: ", "Content-Length: ", "Transfer-Encoding: "
  };

  const int max = CONFIG_WEBCLIENT_MAXHTTPLINE - 2; /* And CR, NUL */
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answer;
  size_t piece;
  int len;
  int i;

  for (len = max - 3; len < 2 * max + 10; len = wct_next_length(len))
    {
      for (piece = 0; piece <= 1; piece++)
        {
          FAR char *p = s->text;

          strlcpy(p, WCT_OK "X-Test: ", 64);
          p = s->text + strlen(WCT_OK);
          memset(p + 8, 'v', len - 8);
          strlcpy(p + len, "\r\nX-End: 1\r\n\r\nhello", 32);

          answer.data = s->text;
          answer.len  = strlen(s->text);
          answer.end  = 0;
          ctx = wct_begin(s, &answer, 1, "https://a.test/");
          s->script.piece = piece;
          assert_int_equal(wct_perform(ctx, &s->script), 0);
          assert_string_equal(s->script.body, "hello");
          assert_int_equal(s->script.nheaders, 2);
          assert_int_equal(s->script.ntruncated, len > max);
          assert_int_equal(strcspn(s->script.headers, "\n"),
                           len > max ? max + 1 : len);
        }
    }

  for (i = 0; i < nitems(names); i++)
    {
      snprintf(s->text, sizeof(s->text), WCT_OK "%s", names[i]);
      len = strlen(s->text);
      memset(s->text + len, ' ', WCT_TOOLONG);
      strlcpy(s->text + len + WCT_TOOLONG, "/\r\n\r\n", 8);
      answer.data = s->text;
      answer.len  = strlen(s->text);
      answer.end  = 0;
      ctx = wct_begin(s, &answer, 1, "https://a.test/");
      assert_int_equal(wct_perform(ctx, &s->script),
                       i <= 1 ? 0 : -E2BIG);
    }

  /* The value of Location is only needed for a redirection */

  strlcpy(s->text, "HTTP/1.1 302 Found\r\nLocation: /", 64);
  len = strlen(s->text);
  memset(s->text + len, 'x', WCT_TOOLONG);
  strlcpy(s->text + len + WCT_TOOLONG, "\r\n\r\n", 8);
  answer.len = strlen(s->text);
  ctx = wct_begin(s, &answer, 1, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script),
                   WCT_MAX_REDIRECT > 0 ? -E2BIG : -ELOOP);

  /* A long line without a colon, and a long status */

  len = 5 * CONFIG_WEBCLIENT_MAXHTTPLINE;
  memset(s->text, 'x', len);
  memcpy(s->text, WCT_OK, strlen(WCT_OK));
  strlcpy(s->text + len, "\r\n\r\n", 8);
  answer.len = strlen(s->text);
  ctx = wct_begin(s, &answer, 1, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script), -E2BIG);

  memset(s->text, 'x', len);
  memcpy(s->text, "HTTP/1.1 200 ", 13);
  ctx = wct_begin(s, &answer, 1, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script), -E2BIG);
}

/****************************************************************************
 * Name: test_chunk_line_lengths
 *
 * Description:
 *   A long line with the size of a chunk is right if it has an extension.
 *
 ****************************************************************************/

static void test_chunk_line_lengths(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answer;
  FAR char *p = s->text;
  int len;
  int ret;

  strlcpy(p, WCT_OK "Transfer-Encoding: chunked\r\n\r\n", 128);
  p  += strlen(p);
  len = 2 * CONFIG_WEBCLIENT_MAXHTTPLINE;
  memset(p, '0', len);
  strlcpy(p + len, "5\r\nhello\r\n0\r\n\r\n", 32);
  answer.data = s->text;
  answer.len  = strlen(s->text);
  answer.end  = 0;
  ctx = wct_begin(s, &answer, 1, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script), -E2BIG);

  /* An extension that fits, and one that is too long */

  for (len = CONFIG_WEBCLIENT_MAXHTTPLINE / 2;
       len <= 2 * CONFIG_WEBCLIENT_MAXHTTPLINE;
       len += CONFIG_WEBCLIENT_MAXHTTPLINE)
    {
      strlcpy(p, "5;a=", 8);
      memset(p + 4, 'x', len);
      strlcpy(p + 4 + len, "\r\nhello\r\n0\r\n\r\n", 32);
      answer.len = strlen(s->text);
      ctx = wct_begin(s, &answer, 1, "https://a.test/");
      ret = wct_perform(ctx, &s->script);
      assert_int_equal(ret, 0);
      assert_string_equal(s->script.body, "hello");
    }
}

/****************************************************************************
 * Name: test_reason
 ****************************************************************************/

static void test_reason(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 404 Not Found\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(ctx->http_status, 404);
  assert_string_equal(s->script.reason, "Not Found");

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->http_reason_len = 4;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.reason, "Not");

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->http_reason = NULL;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
}

/****************************************************************************
 * Name: test_redirect_limit
 ****************************************************************************/

static void test_redirect_limit(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  s->script.repeat = true;
  assert_int_equal(wct_perform(ctx, &s->script), -ELOOP);
  assert_int_equal(s->script.nconnect, WCT_MAX_REDIRECT + 1);
  assert_int_equal(ctx->http_status, 302);
}

/****************************************************************************
 * Name: test_redirect_long_header
 *
 * Description:
 *   A redirection with a line of 4203 bytes.  For each split, each end of
 *   the first connection and each error in the second one there is either
 *   the file, or an error that is not EPROTO; never a success with the
 *   status 302.
 *
 ****************************************************************************/

static void test_redirect_long_header(FAR void **state)
{
  static const char begin[] =
    "HTTP/1.1 302 Found\r\n"
    "Date: Mon, 28 Dec 2026 12:00:00 GMT\r\n"
    "Content-Type: text/html; charset=utf-8\r\n"
    "Content-Length: 0\r\n"
    "Location: https://b.test/x\r\n"
    "Content-Security-Policy: ";

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answers[2];
  size_t len;
  size_t i;
  int ret;

  WCT_NEEDS_REDIRECT();

  strlcpy(s->text, begin, sizeof(s->text));
  len = strlen(s->text);
  memset(s->text + len, 'p', 4203 - 25);
  len += 4203 - 25;
  strlcpy(s->text + len, "\r\nServer: a\r\n\r\n", 32);
  len = strlen(s->text);

  answers[0].data = s->text;
  answers[0].len  = len;
  answers[0].end  = 0;
  answers[1]      = g_hello[0];

  for (i = 0; i <= len; i += WCT_STEP(199))
    {
      /* Two pieces */

      ctx = wct_begin(s, answers, 2, "https://a.test/");
      s->script.split = i;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(ctx->http_status, 200);

      /* The first connection ends too early */

      answers[0].len = i;
      ctx = wct_begin(s, answers, 2, "https://a.test/");
      ret = wct_perform(ctx, &s->script);
      assert_int_equal(ret, i < len ? -ECONNABORTED : 0);
      answers[0].len = len;
    }

  /* The second connection fails at each point */

  for (i = 0; i <= g_hello[0].len; i++)
    {
      answers[1].len = i;
      answers[1].end = -ECONNRESET;
      ctx = wct_begin(s, answers, 2, "https://a.test/");
      ret = wct_perform(ctx, &s->script);
      assert_true(ret == -ECONNRESET ||
                  (ret == 0 && ctx->http_status == 200));
    }

  answers[1] = g_hello[0];
  for (i = 0; i < 100; i++)
    {
      ctx = wct_begin(s, answers, 2, "https://a.test/");
      s->script.fail_connection = 2;
      s->script.send_error      = -ECONNRESET;
      s->script.send_error_at   = i;
      ret = wct_perform(ctx, &s->script);
      assert_true(ret == -ECONNRESET ||
                  (ret == 0 && ctx->http_status == 200));
    }

  ctx = wct_begin(s, answers, 2, "https://a.test/");
  s->script.fail_connection = 2;
  s->script.connect_error   = -EIO;
  assert_int_equal(wct_perform(ctx, &s->script), -EIO);
  assert_int_equal(ctx->http_status, 302);
}

/****************************************************************************
 * Name: test_no_redirect
 *
 * Description:
 *   With WEBCLIENT_FLAG_NO_REDIRECT a redirection is an answer like the
 *   others, also without Location, or if that is longer than a line.
 *
 ****************************************************************************/

static void test_no_redirect(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
  struct wct_answer_s answers[3] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\n"
               "Content-Length: 5\r\n\r\nmoved"),
    WCT_ANSWER("HTTP/1.1 303 See Other\r\nTransfer-Encoding: chunked\r\n"
               "\r\n5\r\nmoved\r\n0\r\n\r\n")
  };

  size_t len;
  int i;

  len = snprintf(s->text, sizeof(s->text),
                 "HTTP/1.1 304 Not Modified\r\nLocation: /");
  s->text[11] = '1';
  memset(s->text + len, 'x', WCT_TOOLONG);
  len += WCT_TOOLONG;
  strlcpy(s->text + len, "\r\n\r\nmoved", 16);
  answers[2].data = s->text;
  answers[2].len  = strlen(s->text);

  for (i = 0; i < 6; i++)
    {
      wct_begin(s, &answers[i / 2], 1, NULL);
      s->script.nonblock = (i & 1) != 0;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      ctx->url    = "https://a.test/";
      ctx->flags |= WEBCLIENT_FLAG_NO_REDIRECT;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(ctx->http_status, i < 4 ? 302 + i / 2 : 301);
      assert_string_equal(s->script.body, "moved");
      assert_int_equal(s->script.nheaders, i < 2 ? 2 : 1);
      assert_int_equal(s->script.ntruncated, i / 4);
      assert_int_equal(s->script.nconnect, 1);
    }
}

/****************************************************************************
 * Name: test_all_headers
 *
 * Description:
 *   With WEBCLIENT_FLAG_ALL_HEADERS the callback also gets the status line
 *   and the empty line, of each final answer.
 *
 ****************************************************************************/

static void test_all_headers(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 100 Continue\r\nX-Test: 1\r\n\r\n"
               "HTTP/1.1 200 OK\r\nX-Test: 2\r\nX-Fold: a\r\n b\r\n"
               "Transfer-Encoding: chunked\r\n\r\n"
               "5\r\nhello\r\n0\r\nX-Test: 3\r\n\r\n"),
    WCT_ANSWER("HTTP/1.0 404\nX-Test: 1\r\n\r\nhello"),
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\n\r\nmoved"),
    WCT_ANSWER(WCT_HELLO)
  };

  static const char * const headers[] =
  {
    "HTTP/1.1 200 OK\nX-Test: 2\nX-Fold: a b\n"
    "Transfer-Encoding: chunked\n\n",
    "HTTP/1.0 404\nX-Test: 1\n\n",
    "HTTP/1.1 302 Found\nLocation: /x\n\n"
    "HTTP/1.1 200 OK\nContent-Length: 5\n\n"
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_change_s change;
  int n = WCT_MAX_REDIRECT > 0 ? 6 : 4;
  int i;

  for (i = 0; i < n; i++)
    {
      ctx = wct_begin_change(s, &change, &answers[i / 2], i < 4 ? 1 : 2,
                             (i & 1) != 0);
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_string_equal(s->script.headers, headers[i / 2]);
      assert_string_equal(s->script.body, "hello");
      assert_int_equal(s->script.ntruncated, 0);
    }

  /* Without a callback there is nobody to get them */

  ctx = wct_begin_change(s, &change, &answers[0], 1, false);
  ctx->header_callback = NULL;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.body, "hello");

  /* An error of the callback ends the request, at both lines */

  for (i = 0; i < 2; i++)
    {
      ctx = wct_begin_change(s, &change, &answers[0], 1, false);
      change.at  = i == 0 ? "HTTP/1.1 200 OK" : "";
      change.ret = -ECANCELED;
      assert_int_equal(wct_perform(ctx, &s->script), -ECANCELED);
      assert_int_equal(s->script.nheaders, i == 0 ? 1 : 5);
      assert_int_equal(s->script.bodylen, 0);

      /* Another result changes nothing */

      ctx = wct_begin_change(s, &change, &answers[0], 1, false);
      change.at  = i == 0 ? "HTTP/1.1 200 OK" : "";
      change.ret = 1;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_string_equal(s->script.body, "hello");
    }
}

/****************************************************************************
 * Name: test_redirect_change
 *
 * Description:
 *   With WEBCLIENT_FLAG_ALL_HEADERS the callback decides what the request
 *   after a redirection is.
 *
 ****************************************************************************/

static void test_redirect_change(FAR void **state)
{
  static const struct wct_answer_s answers[][2] =
  {
    {
      WCT_ANSWER("HTTP/1.1 303 See Other\r\nLocation: /x\r\n"
                 "X-Test: 1\r\n\r\n"),
      WCT_ANSWER(WCT_HELLO)
    },
    {
      WCT_ANSWER("HTTP/1.1 307 Temporary Redirect\r\nLocation: /x\r\n"
                 "X-Test: 1\r\n\r\n"),
      WCT_ANSWER(WCT_HELLO)
    }
  };

  static const char * const headers[] =
  {
    "X-Test: 1", "Content-Type: text/plain"
  };

  /* The first one is what the request already has: it changes nothing */

  static const struct wct_second_s changes[] =
  {
    {
      "POST", 2, 4, "\r\nContent-Length: 4\r\n"
    },
    {
      "GET", 1, 0, NULL
    },
    {
      "PUT", 2, 0, "\r\nContent-Length: 0\r\n"
    },
    {
      "POST", 0, 2, "\r\nContent-Length: 2\r\n"
    }
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_change_s change;
  char line[32];
  int i;

  WCT_NEEDS_REDIRECT();
  WCT_NEEDS_UPLOAD();

  for (i = 0; i < 8 * nitems(changes); i++)
    {
      int n = i / 8;

      ctx = wct_begin_change(s, &change, answers[i & 1], 2, (i & 2) != 0);
      ctx->method   = "POST";
      ctx->headers  = headers;
      ctx->nheaders = 2;
      webclient_set_static_body(ctx, "data", 4);

      change.at       = (i & 4) != 0 ? "" : "Location: /x";
      change.method   = changes[n].method;
      change.nheaders = changes[n].nheaders;
      change.bodylen  = changes[n].bodylen;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(s->script.nconnect, 2);
      assert_string_equal(s->script.body, "hello");

      snprintf(line, sizeof(line), "%s /x HTTP/1.1\r\n",
               changes[n].method);
      assert_int_equal(strncmp(s->script.request, line, strlen(line)), 0);
      assert_int_equal(strstr(s->script.request, headers[0]) != NULL,
                       changes[n].nheaders > 0);
      assert_int_equal(strstr(s->script.request, headers[1]) != NULL,
                       changes[n].nheaders > 1);
      assert_int_equal(strstr(s->script.request, "Content-Length") != NULL,
                       changes[n].length != NULL);
      if (changes[n].length != NULL)
        {
          assert_non_null(strstr(s->script.request, changes[n].length));
        }

      assert_int_equal(strlen(strstr(s->script.request, "\r\n\r\n") + 4),
                       changes[n].bodylen);
    }

  /* Without a callback, the rule for 303 is as without the flag */

  ctx = wct_begin_change(s, &change, answers[0], 2, false);
  ctx->header_callback = NULL;
  ctx->method          = "POST";
  webclient_set_static_body(ctx, "data", 4);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(strncmp(s->script.request, "GET /x ", 7), 0);
}

/****************************************************************************
 * Name: test_redirect_tls_ctx
 *
 * Description:
 *   The callback gives another TLS context for the next connection.  The
 *   one that is open keeps its own until its end.
 *
 ****************************************************************************/

static void test_redirect_tls_ctx(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: https://b.test/x\r\n"
               "X-Test: 1\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR struct wct_script_s *other;
  struct wct_change_s change;
  int i;

  WCT_NEEDS_REDIRECT();

  other = malloc(sizeof(*other));
  assert_non_null(other);
  for (i = 0; i < 4; i++)
    {
      ctx = wct_begin_change(s, &change, &answers[0], 1, (i & 1) != 0);
      wct_script_init(other, &answers[1], 1);
      other->nonblock = s->script.nonblock;
      change.at      = (i & 2) != 0 ? "" : "Location: https://b.test/x";
      change.tls_ctx = other;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_string_equal(s->script.last, "a.test:443");
      assert_string_equal(s->script.body, "hello");
      assert_int_equal(s->script.nconnect, 1);
      assert_string_equal(other->last, "b.test:443");
      assert_int_equal(other->nconnect, 1);
      assert_int_equal(other->nclose, 1);
      assert_int_equal(other->nmisuse, 0);
    }

  free(other);
}

/****************************************************************************
 * Name: test_errors
 *
 * Description:
 *   The connection fails at each point of a request with a body, and of the
 *   answer.  The application gets this error, and nothing stays open.
 *
 ****************************************************************************/

static void test_errors(FAR void **state)
{
  static const struct wct_answer_s until_close[] =
  {
    WCT_ANSWER_END(WCT_OK "X-Test: 1\r\n\r\nhello", -ENETDOWN)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_answer_s answer;
  size_t len;
  size_t i;
  int block;

  ctx = wct_begin(s, until_close, 1, "https://a.test/x");
  s->script.connect_error = -ENETUNREACH;
  assert_int_equal(wct_perform(ctx, &s->script), -ENETUNREACH);
  assert_int_equal(ctx->http_status, 0);

  wct_begin(s, g_hello, 1, NULL);
  ctx = &s->ctx;
  ctx->url = "https://a.test/x";
  webclient_set_static_body(ctx, "data", WCT_BODYLEN(4));
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  len = s->script.requestlen;

  for (block = 0; block <= 1; block++)
    {
      for (i = 0; i < len; i++)
        {
          wct_begin(s, g_hello, 1, NULL);
          s->script.nonblock = block == 0;
          wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
          ctx->url = "https://a.test/x";
          webclient_set_static_body(ctx, "data", WCT_BODYLEN(4));
          s->script.send_error    = -ENETDOWN;
          s->script.send_error_at = i;
          assert_int_equal(wct_perform(ctx, &s->script), -ENETDOWN);
          assert_int_equal(s->script.requestlen, i);
        }

      for (i = 0; i <= until_close[0].len; i++)
        {
          answer     = until_close[0];
          answer.len = i;
          wct_begin(s, &answer, 1, NULL);
          s->script.nonblock = block == 0;
          wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
          ctx->url = "https://a.test/x";
          assert_int_equal(wct_perform(ctx, &s->script), -ENETDOWN);
        }
    }
}

/****************************************************************************
 * Name: test_connect_later
 *
 * Description:
 *   A connection that is not ready yet.  Without blocking, this is no error,
 *   and webclient_abort() closes it.
 *
 ****************************************************************************/

static void test_connect_later(FAR void **state)
{
  static const int later[] =
  {
    -EINPROGRESS, -EALREADY, -EAGAIN
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int i;

  WCT_NEEDS_NONBLOCKING();
  ctx = wct_begin(s, g_hello, 1, "https://a.test/");
  ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
  for (i = 0; i < nitems(later); i++)
    {
      s->script.connect_later = later[i];
      assert_int_equal(webclient_perform(ctx), -EAGAIN);
    }

  s->script.connect_later = 0;
  assert_int_equal(webclient_perform(ctx), 0);
  assert_string_equal(s->script.body, "hello");
  assert_int_equal(s->script.nconnect, 1);
  assert_int_equal(s->script.nclose, 1);

  for (i = 0; i < nitems(later); i++)
    {
      ctx = wct_begin(s, g_hello, 1, "https://a.test/");
      ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
      s->script.connect_later = later[i];
      assert_int_equal(webclient_perform(ctx), -EAGAIN);
      webclient_abort(ctx);
      assert_int_equal(s->script.nclose, 1);
    }

  /* It was refused after that.  Then there is nothing to close. */

  wct_begin(s, g_hello, 1, NULL);
  s->script.nonblock      = true;
  s->script.connect_error = -ENETUNREACH;
  wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
  ctx->url = "https://a.test/";
  assert_int_equal(wct_perform(ctx, &s->script), -ENETUNREACH);
  assert_int_equal(s->script.nclose, 0);

  for (i = 0; i < nitems(later); i++)
    {
      ctx = wct_begin(s, g_hello, 1, "https://a.test/");
      s->script.connect_error = later[i];
      assert_int_equal(webclient_perform(ctx), later[i]);
    }
}

/****************************************************************************
 * Name: test_abort
 *
 * Description:
 *   webclient_abort() after each number of calls that wait
 *
 ****************************************************************************/

static void test_abort(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
  struct webclient_poll_info info;
  int n = WCT_MAX_REDIRECT > 0 ? 2 : 1;
  int count;
  int ret;
  int i;

  WCT_NEEDS_NONBLOCKING();
  for (count = 1; ; count++)
    {
      wct_begin(s, answers + 2 - n, n, NULL);
      s->script.nonblock  = true;
      s->script.piece     = 1;
      s->script.sendpiece = 1;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      ctx->url = "https://a.test/";

      for (i = 0; i < count; i++)
        {
          ret = webclient_perform(ctx);
          if (ret != -EAGAIN)
            {
              break;
            }

          assert_int_equal(webclient_get_poll_info(ctx, &info), 0);
          assert_int_equal(info.fd, 1234);
        }

      if (ret != -EAGAIN)
        {
          break;
        }

      webclient_abort(ctx);
      assert_int_equal(s->script.nclose, s->script.nconnect);
    }

  assert_int_equal(ret, 0);
  assert_int_equal(s->script.nconnect, n);
  assert_true(count > 100);
}

/****************************************************************************
 * Name: test_pause_in_chunks
 *
 * Description:
 *   A client that does not block, and a pause of the server in the header,
 *   in the size and in the data of a chunk
 *
 ****************************************************************************/

static void test_pause_in_chunks(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER(WCT_OK "Transfer-Encoding: chunked\r\n\r\n"
               "5\r\nhello\r\n0\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
  size_t end = answers[0].len - strlen("\r\n0\r\n\r\n");
  size_t i;

  WCT_NEEDS_NONBLOCKING();
  for (i = 0; i < end; i++)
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
 * Name: test_callbacks
 ****************************************************************************/

static void test_callbacks(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER(WCT_OK "X-Test: 1\r\nX-Stop: 1\r\n\r\nhello")
  };

  static const struct wct_answer_s more[] =
  {
    WCT_ANSWER(WCT_HELLO "This does not belong to the answer")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int i;

  /* The callbacks can end the request */

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->header_callback = wct_stop_header;
  assert_int_equal(wct_perform(ctx, &s->script), -ECANCELED);
  assert_int_equal(s->script.bodylen, 0);

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback = wct_stop_sink;
  assert_int_equal(wct_perform(ctx, &s->script), -ENOSPC);

  /* None of them is needed, and there is the old one */

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback   = NULL;
  ctx->header_callback = NULL;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(s->script.bodylen, 0);

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback = NULL;
  ctx->callback      = wct_old_sink;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.body, "hello");

  /* Another buffer: only with HTTP/1.0 */

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback = wct_swap_sink;
  assert_int_equal(wct_perform(ctx, &s->script), -EINVAL);

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback = wct_move_sink;
  assert_int_equal(wct_perform(ctx, &s->script), -EINVAL);

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback = wct_shrink_sink;
  assert_int_equal(wct_perform(ctx, &s->script), -EINVAL);

  ctx = wct_begin(s, answers, 1, "https://a.test/");
  ctx->sink_callback    = wct_swap_sink;
  ctx->protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  s->script.split       = answers[0].len - 2;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.body, "hello");

  /* No buffer: the address is NULL, or the size is 0 or less.  One byte is
   * enough for the rest of a body.
   */

  for (i = -1; i <= 2; i++)
    {
      ctx = wct_begin(s, answers, 1, "https://a.test/");
      ctx->sink_callback     = wct_no_buffer_sink;
      ctx->sink_callback_arg = &i;
      ctx->protocol_version  = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
      s->script.split        = answers[0].len - 2;
      assert_int_equal(wct_perform(ctx, &s->script), i < 2 ? -EINVAL : 0);
    }

  /* What comes after the body is not looked for in the other buffer */

  ctx = wct_begin(s, more, 1, "https://a.test/");
  ctx->sink_callback    = wct_swap_sink;
  ctx->protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.body, "hello");
}

/****************************************************************************
 * Name: test_header_positive
 *
 * Description:
 *   Only a negative result of the header callback is an error.  Another one
 *   changes nothing: not this line, and not the next one.
 *
 ****************************************************************************/

static void test_header_positive(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\nX-Test: 1\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  WCT_NEEDS_REDIRECT();

  ctx = wct_begin(s, answers, 2, "https://a.test/");
  ctx->header_callback = wct_positive_header;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_string_equal(s->script.headers,
                      "Location: /x\nX-Test: 1\nContent-Length: 5\n");
  assert_string_equal(s->script.body, "hello");
}

/****************************************************************************
 * Name: test_callbacks_later
 *
 * Description:
 *   Without blocking, a callback can return -EAGAIN.  Then it gets the same
 *   data again, and nothing is lost.
 *
 ****************************************************************************/

static void test_callbacks_later(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER(WCT_OK "X-Test: 1\r\nContent-Length: 5\r\n\r\nhello"),
    WCT_ANSWER(WCT_OK "X-Test: 1\r\nTransfer-Encoding: chunked\r\n\r\n"
               "2\r\nhe\r\n3\r\nllo\r\n0\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
#ifdef CONFIG_WEBCLIENT_UPLOAD
  struct wct_upload_s upload;
#endif
  struct wct_later_s later;
  size_t piece;
  int i;

  WCT_NEEDS_NONBLOCKING();
  for (i = 0; i < 6; i++)
    {
      piece = i / 2;
      wct_begin(s, &answers[i & 1], 1, NULL);
      s->script.nonblock = true;
      s->script.piece    = piece;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      memset(&later, 0, sizeof(later));
      later.script             = &s->script;
      ctx->url                 = "https://a.test/";
      ctx->header_callback     = wct_later_header;
      ctx->header_callback_arg = &later;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(later.ncalls, 4);
      assert_string_equal(later.line[0], later.line[1]);
      assert_string_equal(s->script.body, "hello");

      /* The same for the status line and the empty line */

      wct_begin(s, &answers[i & 1], 1, NULL);
      s->script.nonblock = true;
      s->script.piece    = piece;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      memset(&later, 0, sizeof(later));
      later.script             = &s->script;
      ctx->url                 = "https://a.test/";
      ctx->flags              |= WEBCLIENT_FLAG_ALL_HEADERS;
      ctx->header_callback     = wct_later_header;
      ctx->header_callback_arg = &later;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_int_equal(later.ncalls, 8);
      assert_string_equal(later.line[0], "");
      assert_string_equal(later.line[1], "");
      assert_string_equal(s->script.body, "hello");

      wct_begin(s, &answers[i & 1], 1, NULL);
      s->script.nonblock = true;
      s->script.piece    = piece;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      memset(&later, 0, sizeof(later));
      later.script           = &s->script;
      ctx->url               = "https://a.test/";
      ctx->sink_callback     = wct_later_sink;
      ctx->sink_callback_arg = &later;
      assert_int_equal(wct_perform(ctx, &s->script), 0);
      assert_true(later.ncalls >= 2 && !later.again);
      assert_string_equal(s->script.body, "hello");
    }

#ifdef CONFIG_WEBCLIENT_UPLOAD
  /* The body of the request comes later */

  wct_begin(s, answers, 1, NULL);
  s->script.nonblock = true;
  wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
  memset(&upload, 0, sizeof(upload));
  upload.data            = "0123456789";
  upload.part            = 4;
  upload.later           = &s->script;
  ctx->url               = "https://a.test/";
  ctx->method            = "POST";
  ctx->body_callback     = wct_upload;
  ctx->body_callback_arg = &upload;
  ctx->bodylen           = strlen(upload.data);
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(upload.ncalls, 6);
  assert_non_null(strstr(s->script.request, "\r\n\r\n0123456789"));
#endif

  /* The data that must come again is in the buffer */

  wct_begin(s, answers, 1, NULL);
  s->script.nonblock = true;
  wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
  memset(&later, 0, sizeof(later));
  later.script           = &s->script;
  later.swap             = true;
  ctx->url               = "https://a.test/";
  ctx->protocol_version  = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  ctx->sink_callback     = wct_later_sink;
  ctx->sink_callback_arg = &later;
  assert_int_equal(wct_perform(ctx, &s->script), -EINVAL);
}

/****************************************************************************
 * Name: test_timeout_value
 ****************************************************************************/

static void test_timeout_value(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, g_hello, 1, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(s->script.timeout, CONFIG_WEBCLIENT_TIMEOUT);

  ctx = wct_begin(s, g_hello, 1, "https://a.test/");
  ctx->timeout_sec = 77;
  assert_int_equal(wct_perform(ctx, &s->script), 0);
  assert_int_equal(s->script.timeout, 77);
}

/****************************************************************************
 * Name: test_without_tls
 ****************************************************************************/

static void test_without_tls(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, NULL, 0, "https://a.test/");
  ctx->tls_ops = NULL;
  assert_int_equal(wct_perform(ctx, &s->script), -ENOTSUP);
  assert_int_equal(s->script.nconnect, 0);

#ifndef CONFIG_WEBCLIENT_TLS
  /* The option is not set: this is the same */

  ctx = wct_begin(s, NULL, 0, "https://a.test/");
  assert_int_equal(wct_perform(ctx, &s->script), -ENOTSUP);
  assert_int_equal(s->script.nconnect, 0);
#endif
}

#ifndef CONFIG_WEBCLIENT_NONBLOCKING
/****************************************************************************
 * Name: test_without_nonblocking
 ****************************************************************************/

static void test_without_nonblocking(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = wct_begin_net(s, g_hello, 1);

  ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
  assert_int_equal(webclient_perform(ctx), -ENOTSUP);
  wct_server_stop(&s->server);
  assert_int_equal(s->server.naccept, 0);
}
#endif

#ifndef CONFIG_WEBCLIENT_UPLOAD
/****************************************************************************
 * Name: test_without_upload
 *
 * Description:
 *   Data to send is an error, and there is no connection.  A POST without
 *   data is possible, and its length can be a header of the application.
 *
 ****************************************************************************/

static void test_without_upload(FAR void **state)
{
#if defined(CONFIG_WEBCLIENT_TLS) && WCT_MAX_REDIRECT > 0
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  struct wct_change_s change;
#endif

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR const char *header = "Content-Length: 0";
  int i;

  ctx = wct_begin_net(s, g_hello, 1);
  webclient_set_static_body(ctx, "data", 4);
  assert_int_equal(webclient_perform(ctx), -ENOTSUP);
  wct_server_stop(&s->server);
  assert_int_equal(s->server.naccept, 0);

  for (i = 0; i < 2; i++)
    {
      ctx = wct_begin_net(s, g_hello, 1);
      ctx->method   = "POST";
      ctx->headers  = &header;
      ctx->nheaders = i;
      assert_int_equal(webclient_perform(ctx), 0);
      wct_server_stop(&s->server);
      assert_string_equal(s->script.body, "hello");
      assert_non_null(strstr(s->server.requests, "POST /x HTTP/1.1\r\n"));
      assert_int_equal(strstr(s->server.requests, "Content-Length: 0\r\n")
                       != NULL, i == 1);
    }

  errno = 0;
  wct_begin_net(s, g_hello, 1);
  assert_int_equal(wget_post(s->url, "a=1", s->buffer, sizeof(s->buffer),
                             wct_old_sink, &s->script), -1);
  assert_int_equal(errno, ENOTSUP);
  wct_server_stop(&s->server);

#if defined(CONFIG_WEBCLIENT_TLS) && WCT_MAX_REDIRECT > 0
  /* The same if a callback asks for it after a redirection */

  ctx = wct_begin_change(s, &change, answers, 2, false);
  change.at      = "";
  change.bodylen = 4;
  assert_int_equal(wct_perform(ctx, &s->script), -ENOTSUP);
  assert_int_equal(s->script.nconnect, 1);
#endif
}
#endif

#ifndef CONFIG_WEBCLIENT_PROXY
/****************************************************************************
 * Name: test_without_proxy
 *
 * Description:
 *   Without the option a proxy is an error, and there is no connection.
 *
 ****************************************************************************/

static void test_without_proxy(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  ctx = wct_begin(s, NULL, 0, "http://a.test/");
  ctx->proxy = "http://127.0.0.1:1";
  assert_int_equal(wct_perform(ctx, &s->script), -ENOTSUP);
  assert_int_equal(s->script.nconnect, 0);
}
#endif

#if WCT_MAX_REDIRECT == 0
/****************************************************************************
 * Name: test_without_redirect
 *
 * Description:
 *   A redirection ends the request after the header.  The application gets
 *   the status and the header, and can follow it.
 *
 ****************************************************************************/

static void test_without_redirect(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: /x\r\nX-Test: 1\r\n\r\nno"),
    WCT_ANSWER("HTTP/1.1 303 See Other\r\nX-Test: 1\r\n\r\n"),
    WCT_ANSWER("HTTP/1.1 304 Not Modified\r\nLocation: /x\r\n\r\n")
  };

  static const char * const headers[] =
  {
    "Location: /x\nX-Test: 1\n", "X-Test: 1\n", "Location: /x\n"
  };

  static const int results[] =
  {
    -ELOOP, -EPROTO, 0
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = &s->ctx;
  int i;

  for (i = 0; i < 6; i++)
    {
      wct_begin(s, &answers[i / 2], 1, NULL);
      s->script.nonblock = (i & 1) != 0;
      wct_prepare(ctx, &s->script, s->buffer, sizeof(s->buffer));
      ctx->url = "https://a.test/";
      assert_int_equal(wct_perform(ctx, &s->script), results[i / 2]);
      assert_int_equal(ctx->http_status, 302 + i / 2);
      assert_string_equal(s->script.headers, headers[i / 2]);
      assert_int_equal(s->script.bodylen, 0);
      assert_int_equal(s->script.nconnect, 1);
      assert_int_equal(s->script.nclose, 1);
    }
}
#endif

#ifdef WGET_USE_URLENCODE
/****************************************************************************
 * Name: test_post_str
 ****************************************************************************/

static void test_post_str(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  char *names[] =
  {
    "a", "bc", "d"
  };

  char *values[] =
  {
    "1 2", "&=%", ""
  };

  int size = sizeof(s->text);

  assert_ptr_equal(web_post_str(s->text, &size, names[0], values[0]),
                   s->text);
  assert_string_equal(s->text, "a=1+2");
  assert_int_equal(size, 5);
  assert_int_equal(web_post_strlen(names[0], values[0]), 5);

  size = sizeof(s->text);
  assert_ptr_equal(web_posts_str(s->text, &size, names, values, 3),
                   s->text);
  assert_string_equal(s->text, "a=1+2&bc=%26%3D%25&d=");
  assert_int_equal(size, strlen(s->text));
  assert_int_equal(web_posts_strlen(names, values, 3), size);
}
#endif

/****************************************************************************
 * Name: test_net_get
 ****************************************************************************/

static void test_net_get(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx = wct_begin_net(s, g_hello, 1);

  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_int_equal(ctx->http_status, 200);
  assert_string_equal(s->script.body, "hello");
  assert_non_null(strstr(s->server.requests, "GET /x HTTP/1.1\r\n"
                                             "host: 127.0.0.1"));
}

#ifdef CONFIG_WEBCLIENT_NET_LOCAL
/****************************************************************************
 * Name: test_net_local
 *
 * Description:
 *   A server with a unix domain socket.  The URL is only for the request.
 *
 ****************************************************************************/

static void test_net_local(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct sockaddr_un addr;
  char path[64];
  int ret;
  int i;

  snprintf(path, sizeof(path), "/tmp/webclient-%d", (int)getpid());
  for (i = 0; i < 2; i++)
    {
      unlink(path);
      ctx = wct_begin(s, NULL, 0, "http://a.test/x");
      ctx->tls_ops          = NULL;
      ctx->unix_socket_path = path;
      ctx->flags           |= i > 0 ? WCT_NON_BLOCKING : 0;
      wct_server_start_local(&s->server, g_hello, 1, path);
      while ((ret = webclient_perform(ctx)) == -EAGAIN)
        {
          assert_true(wct_wait(ctx, 5000) > 0);
        }

      wct_server_stop(&s->server);
      assert_int_equal(ret, 0);
      assert_string_equal(s->script.body, "hello");
      assert_non_null(strstr(s->server.requests, "GET /x HTTP/1.1\r\n"
                                                 "host: a.test\r\n"));
    }

  /* Nobody is there */

  unlink(path);
  ctx = wct_begin(s, NULL, 0, "http://a.test/x");
  ctx->unix_socket_path = path;
  assert_true(webclient_perform(ctx) < 0);

  /* A path that does not fit is not cut */

  for (i = 0; i < 2; i++)
    {
      memset(s->text, 'p', sizeof(addr.sun_path));
      s->text[sizeof(addr.sun_path) - i] = '\0';
      ctx = wct_begin(s, NULL, 0, "http://a.test/x");
      ctx->unix_socket_path = s->text;
      ret = webclient_perform(ctx);
      assert_true(ret < 0);
      assert_int_equal(ret == -E2BIG, i == 0);
    }

  /* Neither TLS nor a proxy */

  ctx = wct_begin(s, NULL, 0, "https://a.test/x");
  ctx->unix_socket_path = path;
  assert_int_equal(wct_perform(ctx, &s->script), -ENOTSUP);
  assert_int_equal(s->script.nconnect, 0);

  ctx = wct_begin(s, NULL, 0, "http://a.test/x");
  ctx->unix_socket_path = path;
  ctx->proxy            = "http://127.0.0.1:1";
  assert_int_equal(webclient_perform(ctx), -ENOTSUP);
}
#endif

/****************************************************************************
 * Name: test_net_post
 ****************************************************************************/

static void test_net_post(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;

  WCT_NEEDS_UPLOAD();
  ctx = wct_begin_net(s, g_hello, 1);
  ctx->method = "POST";
  webclient_set_static_body(ctx, "data", 4);
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_string_equal(s->server.requests + s->server.requestslen - 8,
                      "\r\n\r\ndata");
}

/****************************************************************************
 * Name: test_net_wget
 *
 * Description:
 *   The old functions.  They return -1 and set errno.
 *
 ****************************************************************************/

static void test_net_wget(FAR void **state)
{
  static const struct wct_answer_s missing[] =
  {
    WCT_ANSWER("HTTP/1.0 404 Not Found\r\n\r\noops")
  };

  FAR struct wct_state_s *s = *state;

  wct_begin_net(s, g_hello, 1);
  assert_int_equal(wget(s->url, s->buffer, sizeof(s->buffer), wct_old_sink,
                        &s->script), 0);
  wct_server_stop(&s->server);
  assert_string_equal(s->script.body, "hello");
  assert_non_null(strstr(s->server.requests, "GET /x HTTP/1.0\r\n"));

#ifdef CONFIG_WEBCLIENT_UPLOAD
  wct_begin_net(s, g_hello, 1);
  assert_int_equal(wget_post(s->url, "a=1", s->buffer, sizeof(s->buffer),
                             wct_old_sink, &s->script), 0);
  wct_server_stop(&s->server);
  assert_string_equal(s->script.body, "hello");
  assert_non_null(strstr(s->server.requests, "POST /x HTTP/1.0\r\n"));
  assert_non_null(strstr(s->server.requests, "\r\nContent-Type: "
                         "application/x-www-form-urlencoded\r\n"));
  assert_string_equal(s->server.requests + s->server.requestslen - 7,
                      "\r\n\r\na=1");
#endif

  /* A page with an error is a page */

  wct_begin_net(s, missing, 1);
  assert_int_equal(wget(s->url, s->buffer, sizeof(s->buffer), wct_old_sink,
                        &s->script), 0);
  wct_server_stop(&s->server);
  assert_string_equal(s->script.body, "oops");

  errno = 0;
  assert_int_equal(wget("nothing", s->buffer, sizeof(s->buffer),
                        wct_old_sink, NULL), -1);
  assert_int_equal(errno, EINVAL);

  errno = 0;
  assert_int_equal(wget_post("nothing", "a=1", s->buffer,
                             sizeof(s->buffer), wct_old_sink, NULL), -1);
  assert_int_equal(errno, WCT_BODYLEN(1) != 0 ? EINVAL : ENOTSUP);
}

/****************************************************************************
 * Name: test_net_errors
 ****************************************************************************/

static void test_net_errors(FAR void **state)
{
  static const struct wct_answer_s nothing[] =
  {
    WCT_ANSWER("")
  };

  static const struct wct_answer_s reset[] =
  {
    WCT_ANSWER_END("", -ECONNRESET)
  };

  static const struct wct_answer_s silent[] =
  {
    WCT_ANSWER_END("", WCT_KEEP_OPEN)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int ret;

  ctx = wct_begin_net(s, nothing, 1);
  assert_int_equal(webclient_perform(ctx), -ECONNABORTED);
  wct_server_stop(&s->server);

  ctx = wct_begin_net(s, reset, 1);
  assert_int_equal(webclient_perform(ctx), -ECONNRESET);
  wct_server_stop(&s->server);

  /* The answer does not come in the time of the application */

  ctx = wct_begin_net(s, silent, 1);
  ctx->timeout_sec = 1;
  assert_int_equal(webclient_perform(ctx), -EAGAIN);
  wct_server_stop(&s->server);

  /* Now nobody listens on the port */

  wct_begin(s, NULL, 0, s->url);
  ctx->tls_ops = NULL;
  assert_int_equal(webclient_perform(ctx), -ECONNREFUSED);

  wct_begin(s, NULL, 0, s->url);
  ctx->tls_ops = NULL;
  ctx->flags  |= WCT_NON_BLOCKING;
  while ((ret = webclient_perform(ctx)) == -EAGAIN)
    {
      assert_int_equal(wct_wait(ctx, 10000), 1);
    }

  assert_int_equal(ret, -ECONNREFUSED);

  /* There is no name */

  ctx = wct_begin(s, NULL, 0, "http:///x");
  assert_int_equal(webclient_perform(ctx), -EHOSTUNREACH);
}

/****************************************************************************
 * Name: test_net_conn
 *
 * Description:
 *   webclient_conn_send() and webclient_conn_recv() when they would block:
 *   'flags' tells what to wait for.
 *
 ****************************************************************************/

static void test_net_conn(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  struct webclient_conn_s conn;
  struct sockaddr_in addr;
  socklen_t len = sizeof(addr);
  ssize_t ret;
  int listenfd;
  int fd;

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
  assert_int_equal(fcntl(conn.sockfd, F_SETFL, O_NONBLOCK), 0);

  assert_int_equal(webclient_conn_recv(&conn, s->text, 1), -EAGAIN);
  assert_int_equal(conn.flags, WEBCLIENT_POLL_INFO_WANT_READ);

  /* Nobody reads, so at some time there is no more room */

  conn.flags = 0;
  memset(s->text, 'x', sizeof(s->text));
  do
    {
      ret = webclient_conn_send(&conn, s->text, sizeof(s->text));
    }
  while (ret > 0);

  assert_int_equal(ret, -EAGAIN);
  assert_int_equal(conn.flags, WEBCLIENT_POLL_INFO_WANT_WRITE);

  webclient_conn_close(&conn);
  close(fd);
  close(listenfd);
}

/****************************************************************************
 * Name: wct_signal_handler and wct_signal_thread
 *
 * Description:
 *   This thread has a lower priority than the one that connects.  So it runs
 *   when connect() waits, and the signal always interrupts connect().
 *
 ****************************************************************************/

#ifdef __NuttX__
static void wct_signal_handler(int signo)
{
}

static FAR void *wct_signal_thread(FAR void *arg)
{
  FAR struct wct_signal_s *sig = arg;
  char byte;
  int count = 0;
  int fd;

  pthread_kill(sig->client, SIGUSR1);
  if (sig->what == WCT_SIGNAL_REFUSE)
    {
      close(sig->listenfd);
    }
  else if (sig->what == WCT_SIGNAL_ACCEPT)
    {
      /* The first connection is the one that has filled the queue */

      close(accept(sig->listenfd, NULL, NULL));
      fd = accept(sig->listenfd, NULL, NULL);
      while (count < 4 && recv(fd, &byte, 1, 0) == 1)
        {
          count = byte == "\r\n\r\n"[count] ? count + 1 : byte == '\r';
        }

      send(fd, WCT_HELLO, strlen(WCT_HELLO), 0);
      close(fd);
    }

  return NULL;
}
#endif

/****************************************************************************
 * Name: test_net_signal
 *
 * Description:
 *   A signal interrupts connect().  The connection goes on, so the request
 *   has the same result as without the signal.  connect() waits because the
 *   queue of the server is full.  Only the scheduler of NuttX ensures that
 *   the signal does not come too early.
 *
 ****************************************************************************/

static void test_net_signal(FAR void **state)
{
#ifndef __NuttX__
  skip();
#else
  static const int results[] =
  {
    0, -ECONNREFUSED, -ETIMEDOUT
  };

  static const struct timeval tv =
  {
    15, 0
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  struct wct_signal_s sig;
  struct sigaction act;
  struct sigaction old;
  struct sched_param param;
  struct sockaddr_in addr;
  pthread_attr_t attr;
  pthread_t thread;
  socklen_t len;
  int policy;
  int ret;
  int fd;
  int i;

  memset(&act, 0, sizeof(act));
  act.sa_handler = wct_signal_handler;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(SIGUSR1, &act, &old), 0);

  for (i = 0; i < nitems(results); i++)
    {
      sig.what     = i;
      sig.client   = pthread_self();
      sig.listenfd = socket(AF_INET, SOCK_STREAM, 0);
      assert_true(sig.listenfd >= 0);
      memset(&addr, 0, sizeof(addr));
      addr.sin_family      = AF_INET;
      addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      len = sizeof(addr);
      assert_int_equal(bind(sig.listenfd, (FAR struct sockaddr *)&addr,
                            sizeof(addr)), 0);
      assert_int_equal(listen(sig.listenfd, 1), 0);

      /* If the request fails too early, accept() must not wait for ever */

      assert_int_equal(setsockopt(sig.listenfd, SOL_SOCKET, SO_RCVTIMEO,
                                  &tv, sizeof(tv)), 0);
      assert_int_equal(getsockname(sig.listenfd,
                                   (FAR struct sockaddr *)&addr, &len), 0);

      /* Fill the queue */

      fd = socket(AF_INET, SOCK_STREAM, 0);
      assert_true(fd >= 0);
      assert_int_equal(connect(fd, (FAR struct sockaddr *)&addr,
                               sizeof(addr)), 0);

      pthread_getschedparam(pthread_self(), &policy, &param);
      param.sched_priority--;
      pthread_attr_init(&attr);
      pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
      pthread_attr_setschedpolicy(&attr, policy);
      pthread_attr_setschedparam(&attr, &param);

      snprintf(s->url, sizeof(s->url), "http://127.0.0.1:%u/x",
               ntohs(addr.sin_port));
      ctx = wct_begin(s, NULL, 0, s->url);
      ctx->tls_ops     = NULL;
      ctx->timeout_sec = i == WCT_SIGNAL_SILENT ? 1 : 20;
      assert_int_equal(pthread_create(&thread, &attr, wct_signal_thread,
                                      &sig), 0);
      ret = webclient_perform(ctx);
      pthread_join(thread, NULL);
      pthread_attr_destroy(&attr);
      close(fd);
      if (i != WCT_SIGNAL_REFUSE)
        {
          close(sig.listenfd);
        }

      assert_int_equal(ret, results[i]);
      assert_string_equal(s->script.body, ret == 0 ? "hello" : "");
    }

  sigaction(SIGUSR1, &old, NULL);
#endif
}

/****************************************************************************
 * Name: test_net_nonblocking
 *
 * Description:
 *   With poll(), as the description of webclient_get_poll_info() says
 *
 ****************************************************************************/

static void test_net_nonblocking(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER_END("", WCT_KEEP_OPEN)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int ret;

  WCT_NEEDS_NONBLOCKING();
  ctx = wct_begin_net(s, g_hello, 1);
  s->server.piece = 1;
  ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
  while ((ret = webclient_perform(ctx)) == -EAGAIN)
    {
      assert_int_equal(wct_wait(ctx, 10000), 1);
    }

  wct_server_stop(&s->server);
  assert_int_equal(ret, 0);
  assert_string_equal(s->script.body, "hello");

  /* The server waits for the end of the connection */

  ctx = wct_begin_net(s, answers, 1);
  ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
  do
    {
      assert_int_equal(webclient_perform(ctx), -EAGAIN);
      wct_wait(ctx, 10);
    }
  while (s->server.requestslen == 0);

  webclient_abort(ctx);
  wct_server_stop(&s->server);
}

/****************************************************************************
 * Name: test_net_redirect
 ****************************************************************************/

static void test_net_redirect(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\nLocation: y\r\n\r\n"),
    WCT_ANSWER(WCT_HELLO)
  };

  FAR struct webclient_context *ctx;

  WCT_NEEDS_REDIRECT();

  ctx = wct_begin_net(s, answers, 2);
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_int_equal(s->server.naccept, 2);
  assert_non_null(strstr(s->server.requests, "GET /x HTTP/1.1\r\n"));
  assert_non_null(strstr(s->server.requests, "GET /y HTTP/1.1\r\n"));
  assert_string_equal(s->script.body, "hello");
}

/****************************************************************************
 * Name: test_net_proxy
 ****************************************************************************/

static void test_net_proxy(FAR void **state)
{
  static const struct wct_url_s bad[] =
  {
    { "http://127.0.0.1", -EINVAL, NULL },
    { "http://127.0.0.1:0", -EINVAL, NULL },
    { "http://127.0.0.1:65536", -EINVAL, NULL },
    { "http://127.0.0.1:1x", -EINVAL, NULL },
    { "http://127.0.0.1:1\r\n", -EINVAL, NULL },
    { "127.0.0.1:1", -EINVAL, NULL },
    { "https://127.0.0.1:1", -ENOTSUP, NULL },
    { "http://127.0.0.1:1/x", -ENOTSUP, NULL },
    { "http://127.0.0.1:1?x", -ENOTSUP, NULL },
  };

  FAR struct wct_state_s *s = *state;
  FAR const char *header = "X-Test: 1";
  FAR const char *proxy_header = "Proxy-Authorization: Basic eA==";
  FAR struct webclient_context *ctx;
  int i;

  WCT_NEEDS_PROXY();

  ctx = wct_begin_net(s, g_hello, 1);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->url            = "http://a.test/x";
  ctx->proxy          = s->url;
  ctx->headers        = &header;
  ctx->nheaders       = 1;
  ctx->proxy_headers  = &proxy_header;
  ctx->proxy_nheaders = 1;
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_string_equal(s->script.body, "hello");
  assert_string_equal(s->server.requests,
                      "GET http://a.test:80/x HTTP/1.1\r\n"
                      "host: a.test\r\n"
                      "X-Test: 1\r\n"
                      "Proxy-Authorization: Basic eA==\r\n"
                      "Connection: close\r\n"
                      WCT_AGENT);

  /* URLs that a proxy cannot have */

  for (i = 0; i < nitems(bad); i++)
    {
      ctx = wct_begin(s, NULL, 0, "http://a.test/x");
      ctx->proxy = bad[i].url;
      assert_int_equal(webclient_perform(ctx), bad[i].ret);
    }
}

/****************************************************************************
 * Name: wct_tunnel_init and the functions of a connection in a tunnel
 *
 * Description:
 *   In place of TLS, send the plain text
 *
 ****************************************************************************/

static int wct_tunnel_init(FAR void *ctx, FAR struct webclient_conn_s *conn,
                           FAR const char *hostname,
                           unsigned int timeout_second,
                           FAR struct webclient_tls_connection **connp)
{
  FAR struct wct_script_s *script = ctx;

  script->timeout = timeout_second;
  strlcpy(script->last, hostname, sizeof(script->last));
  if (script->connect_error != 0)
    {
      return script->connect_error;
    }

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

static int wct_tunnel_poll(FAR void *ctx,
                           FAR struct webclient_tls_connection *conn,
                           FAR struct webclient_poll_info *info)
{
  FAR struct webclient_conn_s *tunnel = (FAR struct webclient_conn_s *)conn;

  info->fd      = tunnel->sockfd;
  info->flags   = tunnel->flags;
  tunnel->flags = 0;
  return 0;
}

static int wct_tunnel_close(FAR void *ctx,
                            FAR struct webclient_tls_connection *conn)
{
  FAR struct wct_script_s *script = ctx;

  script->nclose++;
  webclient_conn_close((FAR struct webclient_conn_s *)conn);
  webclient_conn_free((FAR struct webclient_conn_s *)conn);
  return 0;
}

static const struct webclient_tls_ops g_tunnel_ops =
{
  .send            = wct_tunnel_send,
  .recv            = wct_tunnel_recv,
  .close           = wct_tunnel_close,
  .get_poll_info   = wct_tunnel_poll,
  .init_connection = wct_tunnel_init,
};

/****************************************************************************
 * Name: test_net_https_proxy
 *
 * Description:
 *   https through a proxy: a CONNECT request, and then the real one in the
 *   same connection
 *
 ****************************************************************************/

static void test_net_https_proxy(FAR void **state)
{
  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR const char *header = "X-Test: 1";
  FAR const char *proxy_header = "X-Proxy: 1";
  int i;

  WCT_NEEDS_TLS();
  WCT_NEEDS_PROXY();

  for (i = 0; i < nitems(g_proxies); i++)
    {
      ctx = wct_begin_net(s, g_proxies[i].answers, g_proxies[i].nanswers);
      strlcpy(strrchr(s->url, '/'), "", 2);
      s->script.connect_error = g_proxies[i].init;
      ctx->tls_ops        = &g_tunnel_ops;
      ctx->url            = "https://a.test/x";
      ctx->proxy          = s->url;
      ctx->headers        = &header;
      ctx->nheaders       = 1;
      ctx->proxy_headers  = &proxy_header;
      ctx->proxy_nheaders = 1;
      ctx->timeout_sec    = 11;
      ctx->flags         |= WEBCLIENT_FLAG_ALL_HEADERS;
      assert_int_equal(webclient_perform(ctx), g_proxies[i].ret);
      wct_server_stop(&s->server);
      assert_int_equal(s->server.naccept, 1);
      assert_int_equal(s->script.nclose, i == 0);

      if (i == 0)
        {
          FAR char *second = strstr(s->server.requests, "\r\n\r\n") + 4;
          FAR char *first = strstr(s->server.requests, proxy_header);

          assert_string_equal(s->script.body, "hello");
          assert_string_equal(s->script.last, "a.test");

          /* The answer to CONNECT is not for the application */

          assert_string_equal(s->script.headers,
                              "HTTP/1.1 200 OK\nContent-Length: 5\n\n");
          assert_int_equal(strncmp(s->server.requests,
                                   "CONNECT a.test:443 HTTP/1.1\r\n", 29),
                           0);
          assert_int_equal(strncmp(second, "GET /x HTTP/1.1\r\n", 17), 0);
          assert_null(strstr(second, proxy_header));
          assert_non_null(first);
          assert_true(first < second);
          assert_int_equal(s->script.timeout, 11);
        }
    }

  /* A TLS layer that cannot do it */

  ctx = wct_begin(s, NULL, 0, "https://a.test/x");
  ctx->proxy = "http://127.0.0.1:1";
  assert_int_equal(webclient_perform(ctx), -ENOTSUP);
}

/****************************************************************************
 * Name: test_net_https_proxy_nonblocking
 *
 * Description:
 *   The same without blocking, and an abort while the proxy is silent
 *
 ****************************************************************************/

static void test_net_https_proxy_nonblocking(FAR void **state)
{
  static const struct wct_answer_s silent[] =
  {
    WCT_ANSWER_END("", WCT_KEEP_OPEN)
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  int ret;

  WCT_NEEDS_TLS();
  WCT_NEEDS_NONBLOCKING();
  WCT_NEEDS_PROXY();

  ctx = wct_begin_net(s, g_proxy_good, 2);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->tls_ops = &g_tunnel_ops;
  ctx->url     = "https://a.test/x";
  ctx->proxy   = s->url;
  ctx->flags  |= WEBCLIENT_FLAG_NON_BLOCKING;
  while ((ret = webclient_perform(ctx)) == -EAGAIN)
    {
      assert_int_equal(wct_wait(ctx, 10000), 1);
    }

  wct_server_stop(&s->server);
  assert_int_equal(ret, 0);
  assert_string_equal(s->script.body, "hello");

  ctx = wct_begin_net(s, silent, 1);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->tls_ops = &g_tunnel_ops;
  ctx->url     = "https://a.test/x";
  ctx->proxy   = s->url;
  ctx->flags  |= WEBCLIENT_FLAG_NON_BLOCKING;
  do
    {
      assert_int_equal(webclient_perform(ctx), -EAGAIN);
      wct_wait(ctx, 10);
    }
  while (s->server.requestslen == 0);

  webclient_abort(ctx);
  wct_server_stop(&s->server);
}

/****************************************************************************
 * Name: test_net_tunnel
 *
 * Description:
 *   An application that uses the tunnel for its own protocol.  The library
 *   leaves the first bytes from the other side in the connection.
 *
 ****************************************************************************/

static void test_net_tunnel(FAR void **state)
{
  static const struct wct_answer_s answers[] =
  {
    WCT_ANSWER("HTTP/1.1 200 OK\r\n\r\nbanner")
  };

  static const struct wct_answer_s refused[] =
  {
    WCT_ANSWER("HTTP/1.1 403 Forbidden\r\n\r\noops")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR struct webclient_conn_s *conn = NULL;
  FAR const char *header = "X-Test: 1";
  char data[8];
  size_t len = 0;
  ssize_t ret;

  WCT_NEEDS_PROXY();

  ctx = wct_begin_net(s, answers, 1);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->flags             |= WEBCLIENT_FLAG_TUNNEL;
  ctx->method             = "CONNECT";
  ctx->url                = NULL;
  ctx->headers            = &header;
  ctx->nheaders           = 1;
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
  assert_int_equal(len, 6);
  assert_memory_equal(data, "banner", 6);
  assert_int_equal(strncmp(s->server.requests,
                           "CONNECT a.test:22 HTTP/1.1\r\n", 28), 0);
  assert_null(strstr(s->server.requests, header));
  assert_non_null(strstr(s->server.requests, "\r\nhost: a.test:22\r\n"));

  /* The proxy does not want it: there is no tunnel */

  ctx = wct_begin_net(s, refused, 1);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->flags             |= WEBCLIENT_FLAG_TUNNEL;
  ctx->method             = "CONNECT";
  ctx->proxy              = s->url;
  ctx->tunnel_target_host = "a.test";
  ctx->tunnel_target_port = 22;
  assert_int_equal(webclient_perform(ctx), 0);
  assert_int_equal(ctx->http_status, 403);
  assert_string_equal(s->script.body, "oops");
  wct_server_stop(&s->server);
}

/****************************************************************************
 * Name: test_net_tunnel_answers
 *
 * Description:
 *   A proxy that answers CONNECT with a redirection, or with a body that it
 *   does not have
 *
 ****************************************************************************/

static void test_net_tunnel_answers(FAR void **state)
{
  static const struct wct_answer_s redirect[] =
  {
    WCT_ANSWER("HTTP/1.1 302 Found\r\n"
               "Location: http://b.test/login\r\n\r\n"),
    WCT_ANSWER("HTTP/1.1 403 Forbidden\r\n\r\n")
  };

  static const struct wct_answer_s chunked[] =
  {
    WCT_ANSWER("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
               "Content-Length: 5\r\n\r\n")
  };

  FAR struct wct_state_s *s = *state;
  FAR struct webclient_context *ctx;
  FAR struct webclient_conn_s *conn;
  int ret;

  WCT_NEEDS_PROXY();

  ctx = wct_begin_net(s, redirect, 2);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->flags             |= WEBCLIENT_FLAG_TUNNEL |
                            WEBCLIENT_FLAG_ALL_HEADERS;
  ctx->method             = "CONNECT";
  ctx->proxy              = s->url;
  ctx->tunnel_target_host = "a.test";
  ctx->tunnel_target_port = 22;
  assert_int_equal(webclient_perform(ctx), 0);
  wct_server_stop(&s->server);
  assert_int_equal(s->server.naccept, 1);
  assert_int_equal(ctx->http_status, 302);
  assert_string_equal(s->script.headers, "HTTP/1.1 302 Found\n"
                      "Location: http://b.test/login\n\n");

  /* The empty line comes before the tunnel */

  ctx = wct_begin_net(s, chunked, 1);
  strlcpy(strrchr(s->url, '/'), "", 2);
  ctx->flags             |= WEBCLIENT_FLAG_TUNNEL |
                            WEBCLIENT_FLAG_ALL_HEADERS |
                            WEBCLIENT_FLAG_NO_REDIRECT;
  ctx->method             = "CONNECT";
  ctx->proxy              = s->url;
  ctx->tunnel_target_host = "a.test";
  ctx->tunnel_target_port = 22;
  ret = webclient_perform(ctx);
  if (ret == 0)
    {
      webclient_get_tunnel(ctx, &conn);
      webclient_conn_close(conn);
      webclient_conn_free(conn);
    }

  wct_server_stop(&s->server);
  assert_int_equal(ret, 0);
  assert_string_equal(s->script.headers, "HTTP/1.1 200 OK\n"
                      "Transfer-Encoding: chunked\nContent-Length: 5\n\n");
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

#define WCT_TEST(f) \
  cmocka_unit_test_setup_teardown(f, wct_setup, wct_teardown)

int main(int argc, FAR char *argv[])
{
  static const struct CMUnitTest others[] =
  {
    WCT_TEST(test_request_get),
    WCT_TEST(test_request_host_port),
    WCT_TEST(test_request_post),
    WCT_TEST(test_request_body),
    WCT_TEST(test_request_too_long),
    WCT_TEST(test_urls),
    WCT_TEST(test_url_in_buffer),
    WCT_TEST(test_url_lengths),
    WCT_TEST(test_line_lengths),
    WCT_TEST(test_chunk_line_lengths),
    WCT_TEST(test_reason),
    WCT_TEST(test_redirect_limit),
    WCT_TEST(test_redirect_long_header),
    WCT_TEST(test_no_redirect),
    WCT_TEST(test_all_headers),
    WCT_TEST(test_redirect_change),
    WCT_TEST(test_redirect_tls_ctx),
    WCT_TEST(test_errors),
    WCT_TEST(test_connect_later),
    WCT_TEST(test_abort),
    WCT_TEST(test_pause_in_chunks),
    WCT_TEST(test_callbacks),
    WCT_TEST(test_header_positive),
    WCT_TEST(test_callbacks_later),
    WCT_TEST(test_timeout_value),
    WCT_TEST(test_without_tls),
#ifndef CONFIG_WEBCLIENT_NONBLOCKING
    WCT_TEST(test_without_nonblocking),
#endif
#ifndef CONFIG_WEBCLIENT_UPLOAD
    WCT_TEST(test_without_upload),
#endif
#ifndef CONFIG_WEBCLIENT_PROXY
    WCT_TEST(test_without_proxy),
#endif
#if WCT_MAX_REDIRECT == 0
    WCT_TEST(test_without_redirect),
#endif
#ifdef WGET_USE_URLENCODE
    WCT_TEST(test_post_str),
#endif
    WCT_TEST(test_net_get),
#ifdef CONFIG_WEBCLIENT_NET_LOCAL
    WCT_TEST(test_net_local),
#endif
    WCT_TEST(test_net_post),
    WCT_TEST(test_net_wget),
    WCT_TEST(test_net_errors),
    WCT_TEST(test_net_conn),
    WCT_TEST(test_net_signal),
    WCT_TEST(test_net_nonblocking),
    WCT_TEST(test_net_redirect),
    WCT_TEST(test_net_proxy),
    WCT_TEST(test_net_https_proxy),
    WCT_TEST(test_net_https_proxy_nonblocking),
    WCT_TEST(test_net_tunnel),
    WCT_TEST(test_net_tunnel_answers),
  };

  FAR struct CMUnitTest *cases;
  int ret;
  int i;

  cases = calloc(g_wct_ncases, sizeof(*cases));
  if (cases == NULL)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; i < g_wct_ncases; i++)
    {
      cases[i].name          = g_wct_cases[i].name;
      cases[i].test_func     = test_case;
      cases[i].initial_state = (FAR void *)&g_wct_cases[i];
    }

  ret  = _cmocka_run_group_tests("answers", cases, g_wct_ncases, NULL,
                                 NULL);
  free(cases);
  ret += cmocka_run_group_tests_name("others", others, NULL, NULL);
  ret += wct_protocol_tests();
  ret += wct_unit_tests();
  return ret == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
