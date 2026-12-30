/****************************************************************************
 * apps/testing/net/webclient/webclient_answers.c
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

/* The answers of a server and what the library makes of them */

const struct wct_case_s g_wct_cases[] =
{
  {
    "body-until-close",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, "a.test:443 GET /" }
  },
  {
    "body-until-close-1.0",
    WCT_HTTP_1_0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.0 200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, "a.test:443 GET /" }
  },
  {
    "body-with-length",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-zero",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 0\r\n\r\n")
    },
    { 0, 200, "", 1, NULL }
  },
  {
    "body-empty",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n\r\n")
    },
    { 0, 200, "", 1, NULL }
  },
  {
    "body-too-short",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 6\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "hello", 1, NULL }
  },
  {
    "body-too-long",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 4\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hell", 1, NULL }
  },
  {
    "body-length-open",
    0,
    "https://a.test/",
    {
      WCT_ANSWER_END("HTTP/1.1 200 OK\r\n"
                     "Content-Length: 5\r\n"
                     "\r\n"
                     "hello",
                     WCT_KEEP_OPEN)
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-reset",
    0,
    "https://a.test/",
    {
      WCT_ANSWER_END("HTTP/1.1 200 OK\r\n"
                     "Content-Length: 5\r\n"
                     "\r\n"
                     "hello",
                     -ECONNRESET)
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-spaces",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length:   5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-zeros",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 0005\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-case",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "CONTENT-length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-no-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length:6\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "hello", 1, NULL }
  },
  {
    "body-length-space-after",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5 \r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "body-length-text",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: five\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "body-length-list",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5, 5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "body-length-huge",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 18446744073709551616\r\n"
                 "\r\n"
                 "hello")
    },
    { -ERANGE, 200, "", 1, NULL }
  },
  {
    "body-length-plus",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: +5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "body-length-minus",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: -5\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "status-404",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 404 Not Found\r\n"
                 "Content-Length: 4\r\n"
                 "\r\n"
                 "oops")
    },
    { 0, 404, "oops", 1, NULL }
  },
  {
    "status-500",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 500 Internal Server Error\r\n"
                 "\r\n"
                 "oops")
    },
    { 0, 500, "oops", 1, NULL }
  },
  {
    "status-204",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 204 No Content\r\n\r\n")
    },
    { 0, 204, "", 1, NULL }
  },
  {
    "status-204-open",
    0,
    "https://a.test/",
    {
      WCT_ANSWER_END("HTTP/1.1 204 No Content\r\n\r\n",
                     WCT_KEEP_OPEN)
    },
    { 0, 204, "", 1, NULL }
  },
  {
    "status-304",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 304 Not Modified\r\n\r\n")
    },
    { 0, 304, "", 1, NULL }
  },
  {
    "status-304-length",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 304 Not Modified\r\n"
                 "Content-Length: 5\r\n\r\n")
    },
    { 0, 304, "", 1, NULL }
  },
  {
    "status-305",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 305 Use Proxy\r\n"
                 "Location: https://b.test/\r\n"
                 "\r\n"
                 "x")
    },
    { 0, 305, "x", 1, NULL }
  },
  {
    "status-100",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 100 Continue\r\n"
                 "\r\n"
                 "HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "status-103",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 103 Early Hints\r\n"
                 "Link: </a>\r\n"
                 "\r\n"
                 "HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "status-no-reason",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 \r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "status-no-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "status-only-lf",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "status-tab",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1\t200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 0, "", 1, NULL }
  },
  {
    "status-text",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 0, "", 1, NULL }
  },
  {
    "status-huge",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 99999999999999999999 OK\r\n\r\n")
    },
    { -EINVAL, 0, "", 1, NULL }
  },
  {
    "status-plus",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 +200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 0, "", 1, NULL }
  },
  {
    "status-four-digits",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 2000 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { -EINVAL, 0, "", 1, NULL }
  },
  {
    "status-http-2",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/2 200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { -ECONNABORTED, 0, "", 1, NULL }
  },
  {
    "status-garbage",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("220 mail.test ESMTP\r\n")
    },
    { -ECONNABORTED, 0, "", 1, NULL }
  },
  {
    "status-nothing",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("")
    },
    { -ECONNABORTED, 0, "", 1, NULL }
  },
  {
    "status-reset",
    0,
    "https://a.test/",
    {
      WCT_ANSWER_END("",
                     -ECONNRESET)
    },
    { -ECONNRESET, 0, "", 1, NULL }
  },
  {
    "status-cut",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 O")
    },
    { -ECONNABORTED, 0, "", 1, NULL }
  },
  {
    "header-cut",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Le")
    },
    { -ECONNABORTED, 200, "", 1, NULL }
  },
  {
    "header-no-end",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n")
    },
    { -ECONNABORTED, 200, "", 1, NULL }
  },
  {
    "header-reset",
    0,
    "https://a.test/",
    {
      WCT_ANSWER_END("HTTP/1.1 200 OK\r\n"
                     "Content-Le",
                     -ECONNRESET)
    },
    { -ECONNRESET, 200, "", 1, NULL }
  },
  {
    "header-only-lf",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "header-no-colon",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content\r\n"
                 "\r\n"
                 "hello")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "header-empty-value",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "X-Test:\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "header-continued",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "X-Test: a\r\n"
                 " b\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "header-encoding-gzip",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: gzip, chunked\r\n"
                 "\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "chunked",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-two",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "2\r\n"
                 "he\r\n"
                 "3\r\n"
                 "llo\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-empty",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "", 1, NULL }
  },
  {
    "chunked-zeros",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "0005\r\n"
                 "hello\r\n"
                 "000\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-hex",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "A\r\n"
                 "0123456789\r\n"
                 "a\r\n"
                 "abcdefghij\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "0123456789abcdefghij", 1, NULL }
  },
  {
    "chunked-extension",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5;a=b;c\r\n"
                 "hello\r\n"
                 "0;d\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-extension-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5 ;a=b\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-trailer",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n"
                 "X-Sum: 1\r\n"
                 "X-B: 2\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-404",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 404 Not Found\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "4\r\n"
                 "oops\r\n"
                 "0\r\n\r\n")
    },
    { 0, 404, "oops", 1, NULL }
  },
  {
    "chunked-1.0",
    WCT_HTTP_1_0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-encoding-case",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "transfer-encoding: CHUNKED\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-encoding-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked \r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-encoding-no-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding:chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-open",
    0,
    "https://a.test/",
    {
      WCT_ANSWER_END("HTTP/1.1 200 OK\r\n"
                     "Transfer-Encoding: chunked\r\n"
                     "\r\n"
                     "5\r\n"
                     "hello\r\n"
                     "0\r\n\r\n",
                     WCT_KEEP_OPEN)
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-more",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n"
                 "\r\n"
                 "x")
    },
    { 0, 200, "hello", 1, NULL }
  },
  {
    "chunked-size-text",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "x\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "chunked-size-huge",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "10000000000000000\r\n"
                 "hello\r\n")
    },
    { -ERANGE, 200, "", 1, NULL }
  },
  {
    "chunked-size-nothing",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "chunked-size-only-lf",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "chunked-size-minus",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "-1\r\n"
                 "hello")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "chunked-size-0x",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "0x5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { -EINVAL, 200, "", 1, NULL }
  },
  {
    "chunked-end-text",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "helloxx\r\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "hello", 1, NULL }
  },
  {
    "chunked-end-only-lf",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\n"
                 "0\r\n\r\n")
    },
    { -EPROTO, 200, "hello", 1, NULL }
  },
  {
    "chunked-trailer-only-lf",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "0\r\n"
                 "X: 1\n\r\n")
    },
    { -EPROTO, 200, "", 1, NULL }
  },
  {
    "chunked-cut-size",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5")
    },
    { -ECONNABORTED, 200, "", 1, NULL }
  },
  {
    "chunked-cut-data",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "he")
    },
    { -ECONNABORTED, 200, "he", 1, NULL }
  },
  {
    "chunked-cut-last",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n")
    },
    { -ECONNABORTED, 200, "hello", 1, NULL }
  },
  {
    "chunked-cut-trailer",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n")
    },
    { -ECONNABORTED, 200, "hello", 1, NULL }
  },
  {
    "head-length",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n\r\n")
    },
    { 0, 200, "", 1, NULL },
    .method = "HEAD"
  },
  {
    "head-chunked",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n\r\n")
    },
    { 0, 200, "", 1, NULL },
    .method = "HEAD"
  },
  {
    "post",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 1, "a.test:443 POST /" },
    .method = "POST",
    .post = "data"
  },
  {
    "redirect-301",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 301 Moved Permanently\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-302",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-303",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 303 See Other\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-307",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 307 Temporary Redirect\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-308",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 308 Permanent Redirect\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-300",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 300 Multiple Choices\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "300-no-location",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 300 Multiple Choices\r\n"
                 "Content-Length: 4\r\n\r\n"
                 "list")
    },
    { 0, 300, "list", 1, "a.test:443 GET /" }
  },
  {
    "redirect-same-location-again",
    0,
    "https://a.test/d/x",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: b/c\r\n"
                 "Location: b/c\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/b/c" }
  },
  {
    "redirect-other-location-after",
    0,
    "https://a.test/d/x",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /b\r\n"
                 "Location: ftp://c.test/\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /b" }
  },
  {
    "redirect-empty-segment",
    0,
    "https://a.test/d/x",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test//c/d\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: e\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 3, "b.test:443 GET //c/e" }
  },
  {
    "redirect-port-0",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test:0/x\r\n\r\n")
    },
    { -EINVAL, 302, "", 1, NULL }
  },
  {
    "redirect-body-length",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "moved"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-body-until-close",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "\r\n"
                 "moved"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-body-chunked",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "moved\r\n"
                 "0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-body-chunked-empty",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-to-chunked",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "hello\r\n"
                 "0\r\n\r\n")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-from-chunked-to-length",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Transfer-Encoding: chunked\r\n"
                 "\r\n"
                 "5\r\n"
                 "moved\r\n"
                 "0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-no-location",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Content-Length: 0\r\n\r\n")
    },
    { -EPROTO, 302, "", 1, NULL }
  },
  {
    "redirect-twice-no-location",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /x\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 302 Found\r\n\r\n")
    },
    { -EPROTO, 302, "", 2, "a.test:443 GET /x" }
  },
  {
    "redirect-location-no-space",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location:https://b.test/x\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-location-spaces",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location:  /x \r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /x" }
  },
  {
    "redirect-port",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test:8443/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:8443 GET /x" }
  },
  {
    "redirect-keeps-port",
    0,
    "https://a.test:8443/y",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:8443 GET /x" }
  },
  {
    "redirect-relative-path",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /x" }
  },
  {
    "redirect-relative-name",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/e/x" }
  },
  {
    "redirect-relative-two-letters",
    0,
    "https://a.test/ab/.c/..d/x",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: ef/./.g/y\r\n"
                 "\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /ab/.c/..d/ef/.g/y" }
  },
  {
    "redirect-shorter-host",
    0,
    "https://longer.test/x",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/y\r\n"
                 "\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /y" }
  },
  {
    "redirect-relative-query",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: ?r=2\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/e/f?r=2" }
  },
  {
    "redirect-relative-dots",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: ../x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/x" }
  },
  {
    "redirect-relative-many-dots",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: ../../../../x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /x" }
  },
  {
    "redirect-relative-dot",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: .\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/e/" }
  },
  {
    "redirect-relative-empty",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: \r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/e/f?q=1" }
  },
  {
    "redirect-relative-fragment",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: x#y\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/e/x" }
  },
  {
    "redirect-relative-dots-in-query",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: x?a=/../b\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /d/e/x?a=/../b" }
  },
  {
    "redirect-relative-host",
    0,
    "https://a.test/d/e/f?q=1",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: //b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-unknown-scheme",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: ftp://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n")
    },
    { -ENOTSUP, 302, "", 1, NULL }
  },
  {
    "redirect-bad-url",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: mailto:x@b.test\r\n"
                 "Content-Length: 0\r\n\r\n")
    },
    { -EINVAL, 302, "", 1, NULL }
  },
  {
    "redirect-control",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /a\001b\r\n"
                 "Content-Length: 0\r\n\r\n")
    },
    { -EINVAL, 302, "", 1, NULL }
  },
  {
    "redirect-second-refused",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n")
    },
    { -ECONNREFUSED, 302, "", 2, NULL }
  },
  {
    "redirect-second-nothing",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("")
    },
    { -ECONNABORTED, 302, "", 2, "b.test:443 GET /x" }
  },
  {
    "redirect-second-404",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: https://b.test/x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 404 Not Found\r\n"
                 "\r\n"
                 "oops")
    },
    { 0, 404, "oops", 2, "b.test:443 GET /x" }
  },
  {
    "created-location",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 201 Created\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 2\r\n"
                 "\r\n"
                 "ok")
    },
    { 0, 201, "ok", 1, NULL }
  },
  {
    "created-location-other",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 201 Created\r\n"
                 "Location: urn:x\r\n"
                 "Content-Length: 2\r\n"
                 "\r\n"
                 "ok")
    },
    { 0, 201, "ok", 1, NULL }
  },
  {
    "redirect-303-post",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 303 See Other\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 GET /x" },
    .method = "POST",
    .post = "data"
  },
  {
    "redirect-303-head",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 303 See Other\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n\r\n")
    },
    { 0, 200, "", 2, "a.test:443 HEAD /x" },
    .method = "HEAD"
  },
  {
    "redirect-301-post",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 301 Moved Permanently\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 POST /x" },
    .method = "POST",
    .post = "data"
  },
  {
    "redirect-302-post",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 302 Found\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 POST /x" },
    .method = "POST",
    .post = "data"
  },
  {
    "redirect-307-post",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 307 Temporary Redirect\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 POST /x" },
    .method = "POST",
    .post = "data"
  },
  {
    "redirect-308-post",
    0,
    "https://a.test/",
    {
      WCT_ANSWER("HTTP/1.1 308 Permanent Redirect\r\n"
                 "Location: /x\r\n"
                 "Content-Length: 0\r\n\r\n"),
      WCT_ANSWER("HTTP/1.1 200 OK\r\n"
                 "Content-Length: 5\r\n"
                 "\r\n"
                 "hello")
    },
    { 0, 200, "hello", 2, "a.test:443 POST /x" },
    .method = "POST",
    .post = "data"
  }
};

const int g_wct_ncases = nitems(g_wct_cases);

/****************************************************************************
 * Public Functions
 ****************************************************************************/
