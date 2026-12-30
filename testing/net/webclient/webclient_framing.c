/****************************************************************************
 * apps/testing/net/webclient/webclient_framing.c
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
#include <errno.h>

#include "webclient_test.h"

/****************************************************************************
 * Public Data
 ****************************************************************************/

/* The end of a line, of the header and of the body where it is not clear,
 * and redirections with characters that a request cannot have
 */

const struct wct_case_s g_wct_framing_cases[] =
{
  {
    "framing-length-twice",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 9\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-length-twice-same",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "framing-length-and-chunked",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-length-and-chunked-other",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 3\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-space-before-colon",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length : 9\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-nul",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\0009\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-cr-ends-header",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "\rX: 1\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-lf-in-header",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "framing-chunk-size-only-lf",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "a:5\r\n"
                 "\r\n"
                 "\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "redirect-cr",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /x\rX-Test: 1\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 302, "", 1, NULL }
  },
  {
    "redirect-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /x HTTP/1.1\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /x%20HTTP/1.1" }
  },
  {
    "redirect-user",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://u:p@b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 302, "", 1, NULL }
  }
};

const int g_wct_nframing_cases = nitems(g_wct_framing_cases);

/****************************************************************************
 * Public Functions
 ****************************************************************************/
