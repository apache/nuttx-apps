/****************************************************************************
 * apps/testing/net/webclient/webclient_script.c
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

#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cmocka.h>

#include "webclient_test.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* More than any case needs: the library does not get to the end */

#define WCT_MAXPERFORM 100000

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct webclient_tls_connection
{
  FAR struct wct_script_s *script;  /* The argument of all functions */
  FAR const struct wct_answer_s *answer;
  size_t offset;
  size_t sent;
  int index;
  bool paused;
  bool ended;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_append
 *
 * Description:
 *   Append to a text of a fixed size, and forget what does not fit.
 *
 ****************************************************************************/

static void wct_append(FAR char *text, size_t size, FAR size_t *len,
                       FAR const void *data, size_t datalen)
{
  size_t room = size - 1 - *len;

  if (datalen > room)
    {
      datalen = room;
    }

  if (datalen == 0)
    {
      return;
    }

  memcpy(text + *len, data, datalen);
  *len += datalen;
  text[*len] = '\0';
}

/****************************************************************************
 * Name: wct_event
 *
 * Description:
 *   Keep an event.  The pieces of one text with the same tag are one event.
 *
 ****************************************************************************/

static void wct_event(FAR struct wct_script_s *script, char tag,
                      FAR const void *data, size_t len)
{
  FAR const uint8_t *bytes = data;
  char begin[3];
  size_t i;

  if (tag != script->lastevent || (tag != '>' && tag != '<'))
    {
      begin[0] = '\n';
      begin[1] = tag;
      begin[2] = ' ';
      script->lastevent = '\0';
      wct_append(script->events, sizeof(script->events),
                 &script->eventslen, begin, sizeof(begin));
      script->hash = script->hash * 16777619 ^ (uint8_t)tag;
    }

  for (i = 0; i < len; i++)
    {
      script->hash = (script->hash ^ bytes[i]) * 16777619;
    }

  wct_append(script->events, sizeof(script->events), &script->eventslen,
             data, len);
  script->lastevent = tag;
}

/****************************************************************************
 * Name: wct_again
 *
 * Description:
 *   A connection that does not block says EAGAIN before each operation.
 *
 ****************************************************************************/

static bool wct_again(FAR struct wct_script_s *script)
{
  if (!script->nonblock)
    {
      return false;
    }

  script->waited = !script->waited;
  return script->waited;
}

/****************************************************************************
 * Name: wct_fails
 ****************************************************************************/

static bool wct_fails(FAR const struct wct_script_s *script, int connection)
{
  return script->fail_connection == 0 ||
         script->fail_connection == connection;
}

/****************************************************************************
 * Name: wct_connect
 ****************************************************************************/

static int wct_connect(FAR void *ctx, FAR const char *hostname,
                       FAR const char *port, unsigned int timeout_second,
                       FAR struct webclient_tls_connection **connp)
{
  FAR struct wct_script_s *script = ctx;
  FAR struct webclient_tls_connection *conn;
  int index;
  int ret = 0;

  /* This is how a new connection differs from a later call for the same one,
   * which there is without blocking
   */

  conn = script->pending;
  if (*connp != conn)
    {
      script->nmisuse++;
      return -EIO;
    }

  if (conn == NULL)
    {
      conn = calloc(1, sizeof(*conn));
      if (conn == NULL)
        {
          return -ENOMEM;
        }

      conn->script    = script;
      *connp          = conn;
      script->pending = conn;
      script->nconnect++;
      script->timeout = timeout_second;
      snprintf(script->last, sizeof(script->last), "%s:%s", hostname, port);
      wct_event(script, 'C', script->last, strlen(script->last));
      script->requestlen = 0;
      script->request[0] = '\0';
    }

  if (wct_again(script))
    {
      return -EAGAIN;
    }

  if (script->connect_later != 0)
    {
      return script->connect_later;
    }

  script->pending = NULL;
  index = script->nconnect - 1;
  if (script->connect_error != 0 && wct_fails(script, script->nconnect))
    {
      ret = script->connect_error;
    }
  else if (index >= script->nanswers)
    {
      ret   = script->repeat ? 0 : -ECONNREFUSED;
      index = script->nanswers - 1;
    }

  if (ret < 0)
    {
      /* The library does not use *connp any more */

      free(conn);
      return ret;
    }

  conn->answer = &script->answers[index];
  conn->index  = script->nconnect;
  return 0;
}

/****************************************************************************
 * Name: wct_send
 ****************************************************************************/

static ssize_t wct_send(FAR void *ctx,
                        FAR struct webclient_tls_connection *conn,
                        FAR const void *buf, size_t len)
{
  FAR struct wct_script_s *script = ctx;

  script->nmisuse += conn->script != script;
  if (wct_again(script))
    {
      return -EAGAIN;
    }

  if (conn->ended)
    {
      script->nmisuse++;
      return -EPIPE;
    }

  if (script->sendpiece != 0 && len > script->sendpiece)
    {
      len = script->sendpiece;
    }

  if (script->send_error != 0 && wct_fails(script, conn->index))
    {
      if (conn->sent >= script->send_error_at)
        {
          conn->ended = true;
          return script->send_error;
        }

      if (len > script->send_error_at - conn->sent)
        {
          len = script->send_error_at - conn->sent;
        }
    }

  conn->sent += len;
  wct_append(script->request, sizeof(script->request), &script->requestlen,
             buf, len);
  wct_event(script, '>', buf, len);
  return len;
}

/****************************************************************************
 * Name: wct_recv
 ****************************************************************************/

static ssize_t wct_recv(FAR void *ctx,
                        FAR struct webclient_tls_connection *conn,
                        FAR void *buf, size_t len)
{
  FAR struct wct_script_s *script = ctx;
  FAR const struct wct_answer_s *answer = conn->answer;
  size_t left = answer->len - conn->offset;

  script->nmisuse += conn->script != script;
  if (wct_again(script))
    {
      return -EAGAIN;
    }

  if (conn->offset == script->pause && !conn->paused)
    {
      conn->paused = true;
      return -EAGAIN;
    }

  if (conn->ended)
    {
      script->nmisuse++;
      return -EIO;
    }

  if (left == 0)
    {
      conn->ended = true;
      return answer->end;
    }

  if (len > left)
    {
      len = left;
    }

  if (script->piece != 0 && len > script->piece)
    {
      len = script->piece;
    }

  if (conn->offset < script->split && len > script->split - conn->offset)
    {
      len = script->split - conn->offset;
    }

  if (conn->offset < script->pause && len > script->pause - conn->offset)
    {
      len = script->pause - conn->offset;
    }

  memcpy(buf, answer->data + conn->offset, len);
  conn->offset += len;
  return len;
}

/****************************************************************************
 * Name: wct_close
 ****************************************************************************/

static int wct_close(FAR void *ctx,
                     FAR struct webclient_tls_connection *conn)
{
  FAR struct wct_script_s *script = ctx;

  script->nmisuse += conn->script != script;
  script->nclose++;
  script->pending = NULL;
  wct_event(script, 'X', NULL, 0);
  free(conn);
  return 0;
}

/****************************************************************************
 * Name: wct_get_poll_info
 ****************************************************************************/

static int wct_get_poll_info(FAR void *ctx,
                             FAR struct webclient_tls_connection *conn,
                             FAR struct webclient_poll_info *info)
{
  FAR struct wct_script_s *script = ctx;

  script->nmisuse += conn->script != script;
  info->fd    = 1234;
  info->flags = WEBCLIENT_POLL_INFO_WANT_READ;
  return 0;
}

/****************************************************************************
 * Name: wct_header
 ****************************************************************************/

static int wct_header(FAR const char *line, bool truncated, FAR void *arg)
{
  FAR struct wct_script_s *script = arg;
  size_t len = strlen(line);

  script->nheaders++;
  script->ntruncated += truncated;
  wct_append(script->headers, sizeof(script->headers), &script->headerslen,
             line, len);
  wct_append(script->headers, sizeof(script->headers), &script->headerslen,
             "\n", 1);
  wct_event(script, truncated ? 'h' : 'H', line, len);
  return 0;
}

/****************************************************************************
 * Name: wct_same
 *
 * Description:
 *   Is this the expected result?
 *
 ****************************************************************************/

static bool wct_same(FAR const struct wct_expect_s *expect, int ret,
                     unsigned int status,
                     FAR const struct wct_script_s *script)
{
  size_t len = strlen(script->last);

  if (ret != expect->ret || status != expect->status ||
      script->nconnect != expect->nconnect)
    {
      return false;
    }

  if (expect->body != NULL &&
      (script->bodylen != strlen(expect->body) ||
       strcmp(script->body, expect->body) != 0))
    {
      return false;
    }

  /* "HOST:PORT METHOD PATH", and then comes the version */

  return expect->last == NULL ||
         (strncmp(expect->last, script->last, len) == 0 &&
          expect->last[len] == ' ' &&
          strncmp(expect->last + len + 1, script->request,
                  strlen(expect->last) - len - 1) == 0 &&
          strncmp(script->request + strlen(expect->last) - len - 1,
                  " HTTP/1.", 8) == 0);
}

/****************************************************************************
 * Name: wct_again_same
 *
 * Description:
 *   The same answer in other pieces must have the same result.
 *
 ****************************************************************************/

static void wct_again_same(FAR const struct wct_case_s *c,
                           FAR struct wct_script_s *script, uint32_t hash,
                           FAR const char *how, size_t where)
{
  struct webclient_context ctx;
  int ret = wct_run_case(c, script, &ctx);

  if (script->hash != hash)
    {
      print_message("%s: another result with %s %zu: %d, status %u:%s\n",
                    c->name, how, where, ret, ctx.http_status,
                    script->events);
      fail();
    }
}

/****************************************************************************
 * Public Data
 ****************************************************************************/

const struct webclient_tls_ops g_wct_tls_ops =
{
  wct_connect,
  wct_send,
  wct_recv,
  wct_close,
  wct_get_poll_info,
  NULL
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_script_init
 *
 * Description:
 *   A script where the answers come at once, and nothing fails.
 *
 ****************************************************************************/

void wct_script_init(FAR struct wct_script_s *script,
                     FAR const struct wct_answer_s *answers, int nanswers)
{
  memset(script, 0, sizeof(*script));
  script->answers  = answers;
  script->nanswers = nanswers;
  script->split    = WCT_NOWHERE;
  script->pause    = WCT_NOWHERE;
  script->hash     = 2166136261u;
}

/****************************************************************************
 * Name: wct_prepare
 *
 * Description:
 *   Prepare a request over a scripted connection.  The caller sets the URL,
 *   and changes what it needs.
 *
 ****************************************************************************/

void wct_prepare(FAR struct webclient_context *ctx,
                 FAR struct wct_script_s *script, FAR char *buffer,
                 int buflen)
{
  webclient_set_defaults(ctx);
  ctx->protocol_version    = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
  ctx->buffer              = buffer;
  ctx->buflen              = buflen;
  ctx->sink_callback       = wct_sink;
  ctx->sink_callback_arg   = script;
  ctx->header_callback     = wct_header;
  ctx->header_callback_arg = script;
  ctx->http_reason         = script->reason;
  ctx->http_reason_len     = sizeof(script->reason);
  ctx->tls_ops             = &g_wct_tls_ops;
  ctx->tls_ctx             = script;

#ifdef CONFIG_WEBCLIENT_NONBLOCKING
  if (script->nonblock || script->pause != WCT_NOWHERE)
    {
      ctx->flags |= WEBCLIENT_FLAG_NON_BLOCKING;
    }
#else
  /* The same request, but without the pauses */

  script->nonblock = false;
  script->pause    = WCT_NOWHERE;
#endif
}

/****************************************************************************
 * Name: wct_perform
 *
 * Description:
 *   Call webclient_perform() until it has a result.  Each connection must be
 *   closed then, and not be used after its end.
 *
 *   Without blocking, the URL is only there for the first call, if it is not
 *   in the buffer.
 *
 ****************************************************************************/

int wct_perform(FAR struct webclient_context *ctx,
                FAR struct wct_script_s *script)
{
  bool nonblock = (ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0;
  struct webclient_poll_info info;
  FAR char *url = NULL;
  char result[80];
  int count = 0;
  int opened;
  int ret;

  if (nonblock &&
      (ctx->url < ctx->buffer || ctx->url >= ctx->buffer + ctx->buflen))
    {
      url = strdup(ctx->url);
      assert_non_null(url);
      ctx->url = url;
    }

  do
    {
      assert_true(count++ < WCT_MAXPERFORM);
      script->in_callback = false;
      ret = webclient_perform(ctx);
      if (url != NULL)
        {
          memset(url, 'Z', strlen(url));
          free(url);
          url      = NULL;
          ctx->url = NULL;
        }

      if (ret == -EAGAIN && nonblock)
        {
          assert_int_equal(webclient_get_poll_info(ctx, &info), 0);
          assert_int_equal(info.flags == 0, script->in_callback);
        }
    }
  while (ret == -EAGAIN && nonblock);

  snprintf(result, sizeof(result), "%d %u %s", ret, ctx->http_status,
           script->reason);
  wct_event(script, '=', result, strlen(result));

  opened = script->nconnect;
  if (opened > 0 &&
      ((script->connect_error != 0 && wct_fails(script, opened)) ||
       (opened > script->nanswers && !script->repeat)))
    {
      opened--;
    }

  assert_int_equal(script->nclose, opened);
  assert_int_equal(script->nmisuse, 0);
  return ret;
}

/****************************************************************************
 * Name: wct_sink
 ****************************************************************************/

int wct_sink(FAR char **buffer, int offset, int datend, FAR int *buflen,
             FAR void *arg)
{
  FAR struct wct_script_s *script = arg;
  size_t have = script->bodylen;

  assert_true(offset >= 0 && offset < datend && datend <= *buflen);
  if (have > sizeof(script->body) - 1)
    {
      have = sizeof(script->body) - 1;
    }

  wct_append(script->body, sizeof(script->body), &have, *buffer + offset,
             datend - offset);
  script->bodylen += datend - offset;
  wct_event(script, '<', *buffer + offset, datend - offset);
  return 0;
}

/****************************************************************************
 * Name: wct_run_case
 *
 * Description:
 *   Run a case once, with the pieces and pauses that are in the script.
 *
 ****************************************************************************/

int wct_run_case(FAR const struct wct_case_s *c,
                 FAR struct wct_script_s *script,
                 FAR struct webclient_context *ctx)
{
  char buffer[512];
  struct wct_script_s plan = *script;
  int nanswers = 0;

  while (nanswers < WCT_MAXANSWERS && c->answers[nanswers].data != NULL)
    {
      nanswers++;
    }

  wct_script_init(script, c->answers, nanswers);
  script->piece     = plan.piece;
  script->sendpiece = plan.sendpiece;
  script->split     = plan.split;
  script->pause     = plan.pause;
  script->nonblock  = plan.nonblock;

  wct_prepare(ctx, script, buffer, sizeof(buffer));
  ctx->url = c->url;
  if ((c->flags & WCT_HTTP_1_0) != 0)
    {
      ctx->protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
    }

  if (c->method != NULL)
    {
      ctx->method = c->method;
    }

  if (c->post != NULL)
    {
      webclient_set_static_body(ctx, c->post, strlen(c->post));
    }

  if (c->header != NULL)
    {
      ctx->headers  = &c->header;
      ctx->nheaders = 1;
    }

  return wct_perform(ctx, script);
}

/****************************************************************************
 * Name: wct_test_case
 *
 * Description:
 *   Check the result of a case, and that it is the same for each way to
 *   split the answers and, if the library does not block, for each pause.
 *   Without CONFIG_TESTING_WEBCLIENT_FULL there are only some of them.
 *
 ****************************************************************************/

void wct_test_case(FAR const struct wct_case_s *c)
{
  FAR struct wct_script_s *script;
  struct webclient_context ctx;
  size_t longest = 0;
  uint32_t hash;
  size_t i;
  int ret;

  WCT_NEEDS_TLS();
  if (strncmp(c->name, "redirect-", 9) == 0)
    {
      WCT_NEEDS_REDIRECT();
    }

  if (c->post != NULL)
    {
      WCT_NEEDS_UPLOAD();
    }

  script = malloc(sizeof(*script));
  assert_non_null(script);
  wct_script_init(script, NULL, 0);
  ret  = wct_run_case(c, script, &ctx);
  hash = script->hash;

  if (!wct_same(&c->want, ret, ctx.http_status, script))
    {
      print_message("%s: returned %d, status %u, %d connections:%s\n",
                    c->name, ret, ctx.http_status, script->nconnect,
                    script->events);
      fail();
    }

  for (i = 0; i < WCT_MAXANSWERS; i++)
    {
      if (c->answers[i].len > longest)
        {
          longest = c->answers[i].len;
        }
    }

  wct_script_init(script, NULL, 0);
  script->piece     = 1;
  script->sendpiece = 1;
  wct_again_same(c, script, hash, "pieces of", 1);

  for (i = 1; i < longest; i += WCT_STEP(longest / 4 + 1))
    {
      wct_script_init(script, NULL, 0);
      script->split = i;
      wct_again_same(c, script, hash, "a split at", i);
    }

  for (i = 0; i <= longest; i += WCT_STEP(longest / 4 + 1))
    {
      wct_script_init(script, NULL, 0);
      script->pause = i;
      wct_again_same(c, script, hash, "a pause at", i);
    }

  wct_script_init(script, NULL, 0);
  script->nonblock  = true;
  script->piece     = 1;
  script->sendpiece = 7;
  wct_again_same(c, script, hash, "pauses and pieces of", 1);

  free(script);
}
