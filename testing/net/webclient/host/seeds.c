/****************************************************************************
 * apps/testing/net/webclient/host/seeds.c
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

/* Write the first inputs for the fuzz targets, from the tables of the tests.
 * The argument is a directory that has parser, url, client and proxy.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "webclient_test.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char * const g_urls[] =
{
  "http://a.test/", "https://a.test:8443/dir/x?y=1#z", "HTTP://A.test",
  "http://a.test?x", "http://a.test:80/x y", "http://u:p@a.test/",
  "ftp://a.test/", "http://10.0.0.1:/x"
};

static const char * const g_locations[] =
{
  "", "/x", "x/y", "?z=2", "#f", "//b.test/x", "https://b.test:444/x",
  "./x", "../../x/..", "/a/./b/../c?d/../e", "http://A.TEST/", ":x", "x:y"
};

static const char * const g_proxies[] =
{
  "HTTP/1.1 407 Proxy Authentication Required\r\n\r\n",
  "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 2\r\n\r\nno",
  "HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nHTTP/1.1 200 OK\r\n\r\nx",
  "HTTP/1.0 200 Connection established\r\n\r\nHTTP/1.1 204 No\r\n\r\n",
  "HTTP/1.1 100 Go\r\n\r\nHTTP/1.1 200 OK\r\n\r\nHTTP/1.1 200 A\r\n\r\nx",
  "HTTP/1.1 302 Found\r\nLocation: https://b.test/\r\n\r\n", ""
};

static FAR const char *g_dir;
static FAR FILE *g_file;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: put_text and put_file
 ****************************************************************************/

static void put_bytes(FAR const void *data, size_t len)
{
  if (len > 0 && fwrite(data, 1, len, g_file) != len)
    {
      perror("fwrite");
      exit(1);
    }
}

static void put_text(FAR const char *text)
{
  put_bytes(text, strlen(text));
}

static void next_file(FAR const char *kind, FAR const char *name)
{
  char path[512];

  if (g_file != NULL)
    {
      fclose(g_file);
    }

  snprintf(path, sizeof(path), "%s/%s/%s", g_dir, kind, name);
  g_file = fopen(path, "wb");
  if (g_file == NULL)
    {
      perror(path);
      exit(1);
    }
}

/****************************************************************************
 * Name: kind_of
 *
 * Description:
 *   The bits for the method and the version in fuzz_client.c
 *
 ****************************************************************************/

static int kind_of(FAR const struct wct_case_s *c)
{
  int kind = (c->flags & WCT_HTTP_1_0) != 0 ? 0 : 4;

  if (c->method != NULL && strcmp(c->method, "HEAD") == 0)
    {
      kind |= 1;
    }
  else if (c->post != NULL)
    {
      kind |= 2;
    }

  return kind;
}

/****************************************************************************
 * Name: put_case
 *
 * Description:
 *   One case of the tables, for each target
 *
 ****************************************************************************/

static void put_case(FAR const struct wct_case_s *c, int number)
{
  uint8_t begin[3];
  int i;

  /* Flags and the seed for the pieces, then the answer */

  begin[0] = kind_of(c) & 1;
  begin[1] = number;
  next_file("parser", c->name);
  put_bytes(begin, 2);
  put_bytes(c->answers[0].data, c->answers[0].len);

  /* Flags, the seed, the size of the buffer, the URL, and the answers */

  begin[0] = kind_of(c) | (number % 2) << 3;
  begin[1] = number;
  begin[2] = 255;
  next_file("client", c->name);
  put_bytes(begin, 3);
  put_text(c->url);
  put_text("\n");
  for (i = 0; i < WCT_MAXANSWERS && c->answers[i].data != NULL; i++)
    {
      put_text(i > 0 ? "\xff\xfe" : "");
      put_bytes(c->answers[i].data, c->answers[i].len);
    }

  next_file("proxy", c->name);
  put_bytes(begin, 3);
  put_text(c->url);
  put_text("\n");
  for (i = 0; i < WCT_MAXANSWERS && c->answers[i].data != NULL; i++)
    {
      put_text(i > 0 ? "\xff\xfe" : "");
      put_text("HTTP/1.1 200 OK\r\nVia: p\r\n\r\n");
      put_bytes(c->answers[i].data, c->answers[i].len);
    }
}

/****************************************************************************
 * Name: put_urls
 *
 * Description:
 *   Each URL with each Location, and the answers of a proxy
 *
 ****************************************************************************/

static void put_urls(void)
{
  uint8_t begin[3];
  char name[32];
  int n = 0;
  int i;
  int j;

  for (i = 0; i < nitems(g_urls); i++)
    {
      for (j = 0; j < nitems(g_locations); j++, n++)
        {
          begin[0] = n;
          begin[1] = n * 7;
          snprintf(name, sizeof(name), "url-%d-%d", i, j);
          next_file("url", name);
          put_bytes(begin, 2);
          put_text(g_urls[i]);
          put_text("\n");
          put_text(g_locations[j]);
          put_text(n % 3 == 0 ? "\nhttp://p.test:3128/\n" : "\n\n");
          put_text(n % 2 == 0 ? "Cookie: x" : "X-Test: 1");
        }
    }

  /* The last bit is for a tunnel of the application */

  for (i = 0; i < 2 * nitems(g_proxies); i++)
    {
      begin[0] = 4 | (i & 1) << 4;
      begin[1] = i;
      begin[2] = 0;
      snprintf(name, sizeof(name), "proxy-%d", i);
      next_file("proxy", name);
      put_bytes(begin, 3);
      put_text("https://a.test/x\n");
      put_text(g_proxies[i / 2]);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int i;

  if (argc != 2)
    {
      return 1;
    }

  g_dir = argv[1];
  for (i = 0; i < g_wct_ncases; i++)
    {
      put_case(&g_wct_cases[i], i);
    }

  for (i = 0; i < g_wct_nframing_cases; i++)
    {
      put_case(&g_wct_framing_cases[i], i);
    }

  put_urls();
  return fclose(g_file) == 0 ? 0 : 1;
}
