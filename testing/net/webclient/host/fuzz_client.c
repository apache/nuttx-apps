/****************************************************************************
 * apps/testing/net/webclient/host/fuzz_client.c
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

/* Any answers for the complete client.  The input has three bytes that
 * select the kind of request, a line with the URL, and up to four answers
 * with the bytes ff fe between them.  The pieces of the answers and how
 * often a connection has to wait do not matter, all connections and all
 * memory are given back, and each request that was sent is correct.
 *
 * With FUZZ_PROXY all of it goes through a proxy, so for https each answer
 * begins with the one to CONNECT.  Then the result must also be the same as
 * without a proxy.  The other way to use a proxy is a tunnel for the
 * application.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "fake.h"
#include "webclient_internal.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct input_s
{
  FAR const char *method;
  FAR char *url;
  FAR const char *proxy;
  FAR char *answer[FAKE_MAXANSWERS];
  size_t len[FAKE_MAXANSWERS];
  int nanswers;
  int version;
  int buflen;
  bool later;
  bool tunnel;
};

struct run_s
{
  uint64_t hash;
  int ret;
  char last;
  bool later;                  /* Callbacks return EAGAIN */
  bool waited;                 /* The last one did */
  bool again;                  /* EAGAIN came from a callback */
  FAR const void *data;        /* What it got */
  size_t len;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct input_s g_input;
static struct run_s g_run;
static char g_buffer[2048];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: note
 *
 * Description:
 *   Keep what an application gets.  The pieces of a body are not a part of
 *   it.
 *
 ****************************************************************************/

static void note(char what, FAR const void *data, size_t len)
{
  FAR const uint8_t *bytes = data;

  if (what != g_run.last || what != 'B')
    {
      g_run.hash = (g_run.hash ^ what) * 1099511628211ull;
      g_run.last = what;
    }

  while (len-- > 0)
    {
      g_run.hash = (g_run.hash ^ *bytes++) * 1099511628211ull;
    }
}

/****************************************************************************
 * Name: later
 *
 * Description:
 *   Without blocking, a callback can say that it needs more time.  Then it
 *   gets the same data again.
 *
 ****************************************************************************/

static bool later(FAR const void *data, size_t len)
{
  if (!g_run.later)
    {
      return false;
    }

  if (g_run.waited)
    {
      FAKE_CHECK(g_run.data == data && g_run.len == len);
    }

  g_run.data   = data;
  g_run.len    = len;
  g_run.waited = !g_run.waited;
  g_run.again  = g_run.waited;
  return g_run.waited;
}

/****************************************************************************
 * Name: header and sink
 *
 * Description:
 *   The callbacks of the application
 *
 ****************************************************************************/

static int header(FAR const char *line, bool truncated, FAR void *arg)
{
  size_t len = strlen(line);

  FAKE_CHECK(len < CONFIG_WEBCLIENT_MAXHTTPLINE);
  if (later(line, len))
    {
      return -EAGAIN;
    }

  note(truncated ? 'h' : 'H', line, len + 1);
  return 0;
}

static int sink(FAR char **buffer, int offset, int datend, FAR int *buflen,
                FAR void *arg)
{
  FAKE_CHECK(*buffer == g_buffer && *buflen == g_input.buflen);
  FAKE_CHECK(offset >= 0 && offset < datend && datend <= *buflen);
  if (later(*buffer + offset, datend - offset))
    {
      return -EAGAIN;
    }

  note('B', *buffer + offset, datend - offset);
  return 0;
}

/****************************************************************************
 * Name: check_sent
 *
 * Description:
 *   Each request must be correct, and headers must not go to somebody who
 *   should not get them.
 *
 ****************************************************************************/

static void check_sent(void)
{
  bool other = false;
  int i;

  for (i = 0; i < g_fake.nconnect; i++)
    {
      FAR const char *text = g_fake.sent[i];
      size_t tunnel = g_fake.tunnel[i];

      if (g_input.proxy != NULL)
        {
          FAKE_CHECK(tunnel > 0 ||
                     strcmp(g_fake.host[i], "proxy.test:3128") == 0);
        }

      if (tunnel > 0)
        {
          FAKE_CHECK(fake_check_request(text, tunnel, false) == tunnel);
          FAKE_CHECK(strncmp(text, "CONNECT ", 8) == 0);
          FAKE_CHECK(memmem(text, tunnel, "\r\nX-Proxy: 1\r\n", 14) !=
                     NULL);
          FAKE_CHECK(memmem(text, tunnel, "\r\nAuthorization: x\r\n",
                            20) == NULL);
        }

      if (g_fake.nsent[i] > tunnel)
        {
          bool connect = strncmp(text + tunnel, "CONNECT ", 8) == 0;

          fake_check_request(text + tunnel, g_fake.nsent[i] - tunnel,
                             g_input.proxy != NULL && tunnel == 0 &&
                             !connect);
          FAKE_CHECK((memmem(text + tunnel, g_fake.nsent[i] - tunnel,
                             "\r\nX-Proxy: 1\r\n", 14) != NULL) ==
                     (g_input.proxy != NULL && tunnel == 0));
        }

      /* After another server the first one does not get them either */

      if (g_input.proxy == NULL)
        {
          other |= g_fake.tls[i] != g_fake.tls[0] ||
                   strcasecmp(g_fake.host[i], g_fake.host[0]) != 0;
          FAKE_CHECK(!other ||
                     memmem(text, g_fake.nsent[i],
                            "\r\nAuthorization: x\r\n", 20) == NULL);
          FAKE_CHECK(!other ||
                     memmem(text, g_fake.nsent[i],
                            "\r\nProxy-Authorization: x\r\n", 26) == NULL);
        }
    }
}

/****************************************************************************
 * Name: request
 *
 * Description:
 *   Do the request of the input.
 *
 ****************************************************************************/

static void request(uint32_t seed, bool nonblock, bool strip)
{
  static const char * const headers[] =
  {
    "Authorization: x", "X-Test: 1", "Proxy-Authorization: x"
  };

  static const char * const proxy_headers[] =
  {
    "X-Proxy: 1"
  };

  struct webclient_context ctx;
  FAR struct webclient_conn_s *conn = NULL;
  bool tunnel = g_input.tunnel && !strip;
  FAR char *url = strdup(g_input.url);
  char data[64];
  char reason[16];
  ssize_t n;
  int count = 0;
  int i;

  FAKE_CHECK(url != NULL);
  fake_reset();
  g_fake.seed     = seed;
  g_fake.nonblock = nonblock;
  g_fake.strip    = strip;
  for (i = 0; i < g_input.nanswers; i++)
    {
      fake_answer(g_input.answer[i], g_input.len[i]);
    }

  memset(&g_run, 0, sizeof(g_run));
  g_run.later = nonblock && g_input.later;

  webclient_set_defaults(&ctx);
  ctx.url                 = url;
  ctx.proxy               = strip ? NULL : g_input.proxy;
  ctx.protocol_version    = g_input.version;
  ctx.headers             = headers;
  ctx.nheaders            = nitems(headers);
  ctx.proxy_headers       = proxy_headers;
  ctx.proxy_nheaders      = 1;
  ctx.buffer              = g_buffer;
  ctx.buflen              = g_input.buflen;
  ctx.header_callback     = header;
  ctx.sink_callback       = sink;
  ctx.tls_ops             = &g_fake_tls_ops;
  ctx.http_reason         = reason;
  ctx.http_reason_len     = sizeof(reason);
  ctx.method              = g_input.method;
  if (strcmp(ctx.method, "POST") == 0)
    {
      webclient_set_static_body(&ctx, "a=1&b=2", 7);
    }

  if (nonblock)
    {
      ctx.flags |= WEBCLIENT_FLAG_NON_BLOCKING;
    }

  if (tunnel)
    {
      ctx.flags             |= WEBCLIENT_FLAG_TUNNEL;
      ctx.url                = NULL;
      ctx.method             = "CONNECT";
      ctx.tunnel_target_host = "b.test";
      ctx.tunnel_target_port = 22;
    }

  memset(reason, 0, sizeof(reason));
  do
    {
      FAKE_CHECK(count++ < 100000);
      g_run.again = false;
      g_run.ret   = webclient_perform(&ctx);
      free(url);
      url     = NULL;
      ctx.url = NULL;
      if (g_run.ret == -EAGAIN && nonblock)
        {
          fake_check_poll(&ctx, g_run.again);
        }
    }
  while (g_run.ret == -EAGAIN && nonblock);

  FAKE_CHECK(g_run.ret <= 0 && memchr(reason, '\0', sizeof(reason)) != NULL);
  FAKE_CHECK(g_run.ret != 0 || ctx.http_status >= 101);
  note('=', &g_run.ret, sizeof(g_run.ret));
  if (ctx.http_status != 0)
    {
      note('S', &ctx.http_status, sizeof(ctx.http_status));
      note('R', reason, strlen(reason));
    }

  if (tunnel && g_run.ret == 0 && ctx.http_status / 100 == 2)
    {
      /* All that comes after the header belongs to the application */

      webclient_get_tunnel(&ctx, &conn);
      while ((n = webclient_conn_recv(conn, data, sizeof(data))) != 0)
        {
          FAKE_CHECK(n > 0 || n == -EAGAIN);
          if (n > 0)
            {
              note('B', data, n);
            }
        }

      webclient_conn_close(conn);
      webclient_conn_free(conn);
    }

  fake_check_end();
  check_sent();
}

/****************************************************************************
 * Name: next_part
 *
 * Description:
 *   Take the next part of the input, until 'end'.  It is in memory of its
 *   exact size.
 *
 ****************************************************************************/

static FAR char *next_part(FAR const uint8_t **data, FAR size_t *size,
                           FAR const char *end, FAR size_t *len)
{
  size_t nend = strlen(end);
  FAR const uint8_t *next = *size == 0 ? NULL :
                            memmem(*data, *size, end, nend);
  size_t used;
  FAR char *part;

  *len = next == NULL ? *size : (size_t)(next - *data);
  used = next == NULL ? *size : *len + nend;
  part = malloc(*len + 1);
  FAKE_CHECK(part != NULL);
  if (*len > 0)
    {
      memcpy(part, *data, *len);
    }

  part[*len] = '\0';
  *data     += used;
  *size     -= used;
  return part;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: fuzz_one
 ****************************************************************************/

int fuzz_one(FAR const uint8_t *data, size_t size)
{
  static const char * const methods[] =
  {
    "GET", "HEAD", "POST", "GET"
  };

  static struct fake_s direct;
  struct run_s want;
  uint32_t seed;
  size_t len;
  int i;

  if (size < 3 || size > 8192)
    {
      return 0;
    }

  memset(&g_input, 0, sizeof(g_input));
  g_input.method  = methods[data[0] & 3];
  g_input.version = (data[0] & 4) != 0 ?
                    WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1 :
                    WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  g_input.later   = (data[0] & 8) != 0;
#ifdef FUZZ_PROXY
  g_input.tunnel  = (data[0] & 16) != 0;
  g_input.proxy   = "http://proxy.test:3128";
  g_input.buflen  = sizeof(g_buffer);
#else
  g_input.buflen  = data[2] * 4 + 64;
#endif
  seed            = data[1] + 2;
  data           += 3;
  size           -= 3;

  g_input.url = next_part(&data, &size, "\n", &len);
  while (size > 0 && g_input.nanswers < FAKE_MAXANSWERS)
    {
      i = g_input.nanswers++;
      g_input.answer[i] = next_part(&data, &size, "\xff\xfe",
                                    &g_input.len[i]);
    }

  request(0, false, false);
  want = g_run;
  request(1, false, false);
  FAKE_CHECK(g_run.hash == want.hash);
  request(seed, false, false);
  FAKE_CHECK(g_run.hash == want.hash);
  request(1, true, false);
  FAKE_CHECK(g_run.hash == want.hash);
  request(seed, true, false);
  FAKE_CHECK(g_run.hash == want.hash);

#ifdef FUZZ_PROXY
  if (!g_input.tunnel)
    {
      g_input.proxy = NULL;
      request(0, false, true);
      FAKE_CHECK(g_run.hash == want.hash);
      direct = g_fake;

      /* In the tunnel there is the same request as without a proxy */

      g_input.proxy = "http://proxy.test:3128";
      request(0, false, false);
      FAKE_CHECK(direct.nconnect == g_fake.nconnect);
      for (i = 0; i < direct.nconnect; i++)
        {
          len = g_fake.nsent[i] - g_fake.tunnel[i];
          FAKE_CHECK(!direct.tls[i] || g_fake.tunnel[i] == 0 ||
                     (direct.nsent[i] == len &&
                      memcmp(direct.sent[i],
                             g_fake.sent[i] + g_fake.tunnel[i], len) == 0));
          FAKE_CHECK(direct.tls[i] || g_fake.tunnel[i] == 0);
        }
    }
#else
  (void)direct;
#endif

  free(g_input.url);
  for (i = 0; i < g_input.nanswers; i++)
    {
      free(g_input.answer[i]);
    }

  return 0;
}
