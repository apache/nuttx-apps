/****************************************************************************
 * apps/testing/net/webclient/host/fuzz_url.c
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

/* Any URL, and the request for it.  The first two bytes select the kind of
 * request.  Then there are four lines: a URL, the value of a Location
 * header, the URL of a proxy, and a header line of the application.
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
 * Private Data
 ****************************************************************************/

static char g_large[65536];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: next_part
 *
 * Description:
 *   The input is some lines.  Take the next one, in memory of its exact
 *   size.
 *
 ****************************************************************************/

static FAR char *next_part(FAR const uint8_t **data, FAR size_t *size)
{
  FAR const uint8_t *end = *size == 0 ? NULL : memchr(*data, '\n', *size);
  size_t len = end == NULL ? *size : (size_t)(end - *data);
  FAR char *text = malloc(len + 1);

  FAKE_CHECK(text != NULL);
  if (len > 0)
    {
      memcpy(text, *data, len);
    }

  text[len] = '\0';
  *data    += len;
  *size    -= len;
  if (end != NULL)
    {
      (*data)++;
      (*size)--;
    }

  return text;
}

/****************************************************************************
 * Name: check_server
 ****************************************************************************/

static void check_server(FAR const struct wget_server_s *server)
{
  FAR const char *p = server->hostname;

  FAKE_CHECK(memchr(p, '\0', sizeof(server->hostname)) != NULL);
  FAKE_CHECK(server->port != 0);
  for (; *p != '\0'; p++)
    {
      FAKE_CHECK((unsigned char)*p > ' ' && *p != 0x7f);
      FAKE_CHECK(strchr("/?#@:", *p) == NULL);
    }
}

/****************************************************************************
 * Name: check_path
 *
 * Description:
 *   The path as a part of a request.  It fits only if there is also a place
 *   for the end of the string.
 *
 ****************************************************************************/

static void check_path(FAR const char *path)
{
  int len = webclient_copy_path(g_large, sizeof(g_large), path);
  FAR char *dest;
  size_t size;

  FAKE_CHECK(len >= 0 && strlen(g_large) == (size_t)len);
  FAKE_CHECK(strcspn(g_large, " #") == (size_t)len);
  for (size = len > 2 ? len - 2 : 0; size < (size_t)len + 3; size++)
    {
      dest = malloc(size);
      FAKE_CHECK(dest != NULL || size == 0);
      FAKE_CHECK(webclient_copy_path(dest, size, path) ==
                 (size > (size_t)len ? len : -E2BIG));
      FAKE_CHECK(size <= (size_t)len || strcmp(dest, g_large) == 0);
      free(dest);
    }
}

/****************************************************************************
 * Name: check_location
 *
 * Description:
 *   Follow a redirection.  Without another server the server must be the
 *   same as before, and a relative path has no "." or ".." any more.
 *
 ****************************************************************************/

static bool check_location(FAR const char *location,
                           FAR struct wget_server_s *server,
                           FAR char *filename)
{
  struct wget_server_s before = *server;
  bool other = false;
  FAR char *query;
  int ret;

  ret = webclient_follow_location(location, server, filename, &other);
  FAKE_CHECK(ret <= 0);
  if (ret < 0)
    {
      return false;
    }

  check_server(server);
  FAKE_CHECK(other == (before.port != server->port ||
                       before.https != server->https ||
                       strcasecmp(before.hostname, server->hostname) != 0));
  FAKE_CHECK(filename[0] == '/');
  FAKE_CHECK(strlen(filename) < CONFIG_WEBCLIENT_MAXFILENAME);
  check_path(filename);

  if (location[strcspn(location, ":/?#")] != ':' &&
      strncmp(location, "//", 2) != 0)
    {
      FAKE_CHECK(!other);
      strlcpy(g_large, filename, sizeof(g_large));
      query = strchr(g_large, '?');
      if (query != NULL)
        {
          *query = '\0';
        }

      strlcat(g_large, "/", sizeof(g_large));
      FAKE_CHECK(strstr(g_large, "/./") == NULL);
      FAKE_CHECK(strstr(g_large, "/../") == NULL);
    }

  return true;
}

/****************************************************************************
 * Name: check_request
 *
 * Description:
 *   Write a request, in a buffer of each size around the smallest one that
 *   is large enough.
 *
 ****************************************************************************/

static void check_request(FAR struct webclient_context *ctx,
                          FAR struct wget_s *ws)
{
  size_t need;
  size_t size;

  ws->buffer = g_large;
  ws->buflen = sizeof(g_large);
  FAKE_CHECK(webclient_write_request(ctx, ws) == 0);
  need = ws->send_len;
  FAKE_CHECK(ws->send_data == g_large && need < sizeof(g_large));

  /* The body is not in the buffer */

  FAKE_CHECK(ws->body_left == 0 || ws->body_left == ctx->bodylen);
  memset(g_large + need, 'b', ws->body_left);
  FAKE_CHECK(fake_check_request(g_large, need + ws->body_left,
                                ctx->proxy != NULL && !ws->server->https &&
                                (ctx->flags & WEBCLIENT_FLAG_TUNNEL) == 0) ==
             need);

  for (size = need > 2 ? need - 2 : 1; size < need + 3; size++)
    {
      ws->buffer = malloc(size);
      ws->buflen = size;
      FAKE_CHECK(ws->buffer != NULL);
      FAKE_CHECK(webclient_write_request(ctx, ws) ==
                 (size > need ? 0 : -E2BIG));
      FAKE_CHECK(size <= need || (ws->send_len == need &&
                                  memcmp(ws->buffer, g_large, need) == 0));
      free(ws->buffer);
    }

  g_large[need] = '\0';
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
    "GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS", "GET"
  };

  static uint64_t state[(sizeof(struct wget_s) +
                         2 * sizeof(struct wget_server_s)) / 8 + 1];

  FAR struct wget_s *ws = (FAR struct wget_s *)state;
  char filename[CONFIG_WEBCLIENT_MAXFILENAME];
  struct webclient_context ctx;
  FAR char *part[4];
  FAR const char *header;
  unsigned int kind;
  bool ok;
  size_t i;

  if (size < 2 || size > 4096)
    {
      return 0;
    }

  kind  = data[0] | data[1] << 8;
  data += 2;
  size -= 2;
  for (i = 0; i < 4; i++)
    {
      part[i] = next_part(&data, &size);
    }

  memset(state, 0, sizeof(state));
  webclient_set_defaults(&ctx);
  ctx.method           = methods[kind & 7];
  ctx.protocol_version = (kind & 8) != 0 ?
                         WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1 :
                         WEBCLIENT_PROTOCOL_VERSION_HTTP_1_0;
  ctx.bodylen          = (kind & 16) != 0 ? kind >> 8 : 0;
  ws->use_get          = (kind & 32) != 0;

  /* A header of the application must be correct, else the request is wrong
   * as well: this is the responsibility of the application
   */

  header = part[3];
  ok     = strcspn(header, " :") > 0 &&
           header[strcspn(header, " :")] == ':' &&
           strncmp(header, "Content-Length:", 15) != 0;
  for (i = 0; header[i] != '\0'; i++)
    {
      ok = ok && (unsigned char)header[i] >= ' ' && header[i] != 0x7f;
    }

  if (ok)
    {
      ctx.headers        = &header;
      ctx.nheaders       = 1;
      ctx.proxy_headers  = &header;
      ctx.proxy_nheaders = 1;
    }

  if (webclient_parse_proxy(part[2], &ws->server[1]) == 0)
    {
      FAKE_CHECK(!ws->server[1].https);
      check_server(&ws->server[1]);
      ctx.proxy = part[2];
    }

  if (webclient_parse_url(part[0], ws->server, &ws->path,
                          &ws->other_server) >= 0)
    {
      check_server(ws->server);
      FAKE_CHECK(ws->path > part[0] &&
                 ws->path <= part[0] + strlen(part[0]));
      check_path(ws->path);
      ws->other_server = false;
      check_request(&ctx, ws);
      if (ws->server->https && ctx.proxy != NULL)
        {
          ws->connect_proxy = true;
          check_request(&ctx, ws);
          ws->connect_proxy = false;
        }

      filename[0] = '/';
      if (webclient_copy_path(filename + 1, sizeof(filename) - 1,
                              ws->path) >= 0 &&
          check_location(part[1], ws->server, filename))
        {
          ws->path         = filename + 1;
          ws->other_server = true;
          check_request(&ctx, ws);
          FAKE_CHECK(ctx.nheaders == 0 || ctx.proxy != NULL ||
                     strncasecmp(header, "Cookie:", 7) != 0 ||
                     strcasestr(g_large, "\ncookie:") == NULL);
        }
    }

  for (i = 0; i < 4; i++)
    {
      free(part[i]);
    }

  return 0;
}
