/****************************************************************************
 * apps/testing/net/webclient/webclient_units.c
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
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cmocka.h>

#include "webclient_internal.h"
#include "webclient_test.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define WCT_OK      "HTTP/1.1 200 OK\r\n"
#define WCT_CHUNKED WCT_OK "Transfer-Encoding: chunked\r\n\r\n"

/* The begin of the trace of WCT_CHUNKED */

#define WCT_TCHUNKED "S 200 OK\nH Transfer-Encoding|chunked\n.\n"

#define WCT_HEAD    WEBCLIENT_PARSER_HEAD
#define WCT_CONNECT WEBCLIENT_PARSER_CONNECT

/* An answer as a string literal, it can have NUL bytes */

#define WCT_DATA(s) (s), sizeof(s) - 1

/* The longest line that is complete, and what is left of a longer one */

#define WCT_LONGEST (CONFIG_WEBCLIENT_MAXHTTPLINE - 2)
#define WCT_CUT     (CONFIG_WEBCLIENT_MAXHTTPLINE - 1)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct wct_parse_s
{
  FAR const char *name;
  unsigned int flags;
  FAR const char *data;
  size_t len;
  int error;                  /* The first error, or 0 */
  int eof;                    /* What webclient_parser_eof() says then */
  size_t left;                /* Bytes that are not used */

  /* The events, a line for each one:
   *   S 200 OK     the status and the reason
   *   H Name|value a header line, h if it is truncated
   *   .            the end of the header
   *   B bytes      the body, in one piece
   *   E            the end of the answer
   */

  FAR const char *trace;
};

/* The events of one answer */

struct wct_trace_s
{
  char text[CONFIG_WEBCLIENT_MAXHTTPLINE + 300];
  size_t len;                 /* Can be more than the size of 'text' */
  uint32_t hash;              /* Over all of it */
  char last;                  /* The last event */
  size_t used;                /* Bytes that were used */
  size_t nbody;
  int error;
};

/* The parsers and the results of the tests.  They are not on the stack,
 * because their size depends on CONFIG_WEBCLIENT_MAXHTTPLINE.
 */

struct wct_work_s
{
  struct webclient_parser_s p;
  struct webclient_parser_s begin;
  struct webclient_parser_s bytes;
  struct webclient_parser_s part;
  struct webclient_parser_s line;
  struct wct_trace_s t;
  struct wct_trace_s one;
  struct wct_trace_s tbegin;
  struct wct_trace_s tbytes;
  struct wct_trace_s tpart;
};

/* A long part of an answer, for CONFIG_WEBCLIENT_MAXHEADERS */

struct wct_limit_s
{
  FAR const char *begin;
  char fill;
  FAR const char *end;
  size_t before;              /* Bytes that are not counted */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static FAR struct wct_work_s *g_work;

static const struct wct_parse_s g_parses[] =
{
  /* How the body ends */

  {
    "until-close", 0,
    WCT_DATA(WCT_OK
             "\r\nhello"),
    0, 0, 0,
    "S 200 OK\n.\nB hello"
  },
  {
    "until-close-empty", 0,
    WCT_DATA(WCT_OK
             "\r\n"),
    0, 0, 0,
    "S 200 OK\n.\n"
  },
  {
    "length", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 5\r\n\r\nhello"),
    0, 0, 0,
    "S 200 OK\nH Content-Length|5\n.\nB hello\nE\n"
  },
  {
    "length-more", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 5\r\n\r\nhelloHTTP"),
    0, 0, 4,
    "S 200 OK\nH Content-Length|5\n.\nB hello\nE\n"
  },
  {
    "length-short", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 6\r\n\r\nhello"),
    0, -EPROTO, 0,
    "S 200 OK\nH Content-Length|6\n.\nB hello"
  },
  {
    "length-zero", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 0\r\n\r\nx"),
    0, 0, 1,
    "S 200 OK\nH Content-Length|0\n.\nE\n"
  },
  {
    "chunks", 0,
    WCT_DATA(WCT_CHUNKED
             "3\r\nhel\r\n2\r\nlo\r\n0\r\n\r\nx"),
    0, 0, 1,
    WCT_TCHUNKED
    "B hello\nE\n"
  },
  {
    "chunks-none", 0,
    WCT_DATA(WCT_CHUNKED
             "0\r\n\r\n"),
    0, 0, 0,
    WCT_TCHUNKED
    "E\n"
  },
  {
    "chunks-hex", 0,
    WCT_DATA(WCT_CHUNKED
             "00a\r\n0123456789\r\nB\r\nabcdefghijk\r\n00\r\n"
             "\r\n"),
    0, 0, 0,
    WCT_TCHUNKED
    "B 0123456789abcdefghijk\nE\n"
  },
  {
    "chunks-crlf-in-data", 0,
    WCT_DATA(WCT_CHUNKED
             "4\r\n\r\n\r\n\r\n0\r\n\r\n"),
    0, 0, 0,
    WCT_TCHUNKED
    "B \r\n\r\n\nE\n"
  },
  {
    "chunks-extension", 0,
    WCT_DATA(WCT_CHUNKED
             "2;a=b;c\r\nhi\r\n1 \t;d\r\n!\r\n0 \r\n\r\n"),
    0, 0, 0,
    WCT_TCHUNKED
    "B hi!\nE\n"
  },
  {
    "chunks-trailer", 0,
    WCT_DATA(WCT_CHUNKED
             "0\r\nX: 1\r\n folded\r\nno colon\r\n\r\nx"),
    0, 0, 1,
    WCT_TCHUNKED
    "E\n"
  },
  {
    "chunks-encoding-case", 0,
    WCT_DATA(WCT_OK
             "TRANSFER-encoding:\t cHUNKED \t\r\n\r\n"
             "2\r\nhi\r\n0\r\n\r\n"),
    0, 0, 0,
    "S 200 OK\nH TRANSFER-encoding|cHUNKED\n.\nB hi\nE\n"
  },

  /* Answers that never have a body, whatever they say */

  {
    "head", WCT_HEAD,
    WCT_DATA(WCT_OK
             "Content-Length: 5\r\n\r\nx"),
    0, 0, 1,
    "S 200 OK\nH Content-Length|5\n.\nE\n"
  },
  {
    "head-wrong", WCT_HEAD,
    WCT_DATA(WCT_OK
             "Content-Length: x\r\nTransfer-Encoding: y\r\n\r\n"),
    0, 0, 0,
    "S 200 OK\nH Content-Length|x\nH Transfer-Encoding|y\n.\nE\n"
  },
  {
    "head-404", WCT_HEAD,
    WCT_DATA("HTTP/1.0 404 Not Found\r\n\r\n"),
    0, 0, 0,
    "S 404 Not Found\n.\nE\n"
  },
  {
    "connect", WCT_CONNECT,
    WCT_DATA("HTTP/1.1 200 ready\r\n\r\nSSH-2.0"),
    0, 0, 7,
    "S 200 ready\n.\nE\n"
  },
  {
    "connect-chunks", WCT_CONNECT,
    WCT_DATA("HTTP/1.1 299 x\r\nTransfer-Encoding: chunked\r\n\r\n"
             "0\r\n\r\n"),
    0, 0, 5,
    "S 299 x\nH Transfer-Encoding|chunked\n.\nE\n"
  },
  {
    "connect-refused", WCT_CONNECT,
    WCT_DATA("HTTP/1.1 407 x\r\nContent-Length: 2\r\n\r\nno"),
    0, 0, 0,
    "S 407 x\nH Content-Length|2\n.\nB no\nE\n"
  },
  {
    "connect-redirected", WCT_CONNECT,
    WCT_DATA("HTTP/1.1 300 x\r\n\r\nno"),
    0, 0, 0,
    "S 300 x\n.\nB no"
  },
  {
    "204", 0,
    WCT_DATA("HTTP/1.1 204 x\r\nContent-Length: 5\r\n\r\nx"),
    0, 0, 1,
    "S 204 x\nH Content-Length|5\n.\nE\n"
  },
  {
    "304", 0,
    WCT_DATA("HTTP/1.1 304 x\r\nTransfer-Encoding: chunked\r\n\r\nx"),
    0, 0, 1,
    "S 304 x\nH Transfer-Encoding|chunked\n.\nE\n"
  },
  {
    "205-has-a-length", 0,
    WCT_DATA("HTTP/1.1 205 x\r\nContent-Length: 1\r\n\r\nx"),
    0, 0, 0,
    "S 205 x\nH Content-Length|1\n.\nB x\nE\n"
  },
  {
    "101", 0,
    WCT_DATA("HTTP/1.1 101 x\r\nUpgrade: y\r\n\r\nx"),
    0, 0, 1,
    "S 101 x\nH Upgrade|y\n.\nE\n"
  },

  /* Answers before the final one */

  {
    "100", 0,
    WCT_DATA("HTTP/1.1 100 Continue\r\n\r\n"
             WCT_OK
             "\r\nhi"),
    0, 0, 0,
    "S 200 OK\n.\nB hi"
  },
  {
    "100-103-199", 0,
    WCT_DATA("HTTP/1.1 100 \r\n\r\n"
             "HTTP/1.1 103 x\r\nLink: y\r\nContent-Length: 9\r\n\r\n"
             "HTTP/1.1 199\r\nTransfer-Encoding: z\r\n\r\n"
             WCT_OK
             "Content-Length: 2\r\n\r\nhi"),
    0, 0, 0,
    "S 200 OK\nH Content-Length|2\n.\nB hi\nE\n"
  },
  {
    "100-only", 0,
    WCT_DATA("HTTP/1.1 100 Continue\r\n\r\n"),
    0, -ECONNABORTED, 0,
    ""
  },
  {
    "100-cut", 0,
    WCT_DATA("HTTP/1.1 100 Continue\r\nX: 1\r\n"),
    0, -ECONNABORTED, 0,
    ""
  },

  /* Status lines */

  {
    "status-no-reason", 0,
    WCT_DATA("HTTP/1.0 200 \r\n\r\n"),
    0, 0, 0,
    "S 200 \n.\n"
  },
  {
    "status-no-space", 0,
    WCT_DATA("HTTP/1.0 200\r\n\r\n"),
    0, 0, 0,
    "S 200 \n.\n"
  },
  {
    "status-no-space-after-100", 0,
    WCT_DATA("HTTP/1.1 100 Continue\r\n\r\n"
             "HTTP/1.1 200\r\n\r\n"),
    0, 0, 0,
    "S 200 \n.\n"
  },
  {
    "status-only-lf", 0,
    WCT_DATA("HTTP/1.1 999 a b\n\r\n"),
    0, 0, 0,
    "S 999 a b\n.\n"
  },
  {
    "status-099", 0,
    WCT_DATA("HTTP/1.1 099 x\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-two-digits", 0,
    WCT_DATA("HTTP/1.1 20 OK\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-four-digits", 0,
    WCT_DATA("HTTP/1.1 2000 OK\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-plus", 0,
    WCT_DATA("HTTP/1.1 +20 OK\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-two-spaces", 0,
    WCT_DATA("HTTP/1.1  200 OK\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-tab", 0,
    WCT_DATA("HTTP/1.1\t200 OK\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-only-version", 0,
    WCT_DATA("HTTP/1.1\r\n"),
    -EINVAL, -EINVAL, 0,
    ""
  },
  {
    "status-1.2", 0,
    WCT_DATA("HTTP/1.2 200 OK\r\n"),
    -ECONNABORTED, -ECONNABORTED, 0,
    ""
  },
  {
    "status-2", 0,
    WCT_DATA("HTTP/2 200 OK\r\n"),
    -ECONNABORTED, -ECONNABORTED, 0,
    ""
  },
  {
    "status-empty", 0,
    WCT_DATA("\n"),
    -ECONNABORTED, -ECONNABORTED, 0,
    ""
  },
  {
    "status-other", 0,
    WCT_DATA("220 mail ESMTP\r\nx"),
    -ECONNABORTED, -ECONNABORTED, 1,
    ""
  },
  {
    "status-nothing", 0,
    WCT_DATA(""),
    0, -ECONNABORTED, 0,
    ""
  },
  {
    "status-cut", 0,
    WCT_DATA("HTTP/1.1 200 O"),
    0, -ECONNABORTED, 0,
    ""
  },
  {
    "status-nul", 0,
    WCT_DATA("HTTP/1.1 200 O\0K\r\n"),
    -EPROTO, -EPROTO, 3,
    ""
  },
  {
    "status-cr", 0,
    WCT_DATA("HTTP/1.1 200 O\rK\r\n"),
    -EPROTO, -EPROTO, 2,
    ""
  },
  {
    "status-two-cr", 0,
    WCT_DATA("HTTP/1.1 200 OK\r\r\n"),
    -EPROTO, -EPROTO, 1,
    ""
  },

  /* Header lines */

  {
    "header-spaces", 0,
    WCT_DATA(WCT_OK
             "A:1\r\nB:  2 3 \t \r\nC:\r\nD: \t \r\n:e\r\n"
             "F: a:b\r\n\r\n"),
    0, 0, 0,
    "S 200 OK\nH A|1\nH B|2 3\nH C|\nH D|\nH |e\nH F|a:b\n.\n"
  },
  {
    "header-folded", 0,
    WCT_DATA(WCT_OK
             "A: 1\r\n 2\r\n\t3\r\nB:\r\n  4\r\n \r\n\r\n"),
    0, 0, 0,
    "S 200 OK\nH A|1 2 3\nH B|4\n.\n"
  },
  {
    "header-folded-name", 0,
    WCT_DATA(WCT_OK
             "A\r\n : 1\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "header-folded-encoding", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding:\r\n chunked\r\n\r\n0\r\n\r\n"),
    0, 0, 0,
    WCT_TCHUNKED
    "E\n"
  },
  {
    "header-folded-length", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 1\r\n 0\r\n\r\n"),
    -EINVAL, -EINVAL, 2,
    "S 200 OK\n"
  },
  {
    "header-begins-folded", 0,
    WCT_DATA(WCT_OK
             " A: 1\r\n\r\n"),
    -EPROTO, -EPROTO, 8,
    "S 200 OK\n"
  },
  {
    "header-no-colon", 0,
    WCT_DATA(WCT_OK
             "Content\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "header-space-before-colon", 0,
    WCT_DATA(WCT_OK
             "A : 1\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "header-tab-before-colon", 0,
    WCT_DATA(WCT_OK
             "A\t: 1\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "header-only-lf", 0,
    WCT_DATA(WCT_OK
             "A: 1\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "header-end-only-lf", 0,
    WCT_DATA(WCT_OK
             "\nhello"),
    -EPROTO, -EPROTO, 5,
    "S 200 OK\n"
  },
  {
    "header-end-cr", 0,
    WCT_DATA(WCT_OK
             "\rX: 1\r\n"),
    -EPROTO, -EPROTO, 5,
    "S 200 OK\n"
  },
  {
    "header-nul", 0,
    WCT_DATA(WCT_OK
             "A: 1\0002\r\n"),
    -EPROTO, -EPROTO, 3,
    "S 200 OK\n"
  },
  {
    "header-cut", 0,
    WCT_DATA(WCT_OK
             "A: 1\r\nB: 2\r\n"),
    0, -ECONNABORTED, 0,
    "S 200 OK\nH A|1\n"
  },
  {
    "header-other-names", 0,
    WCT_DATA(WCT_OK
             "Content-Lengt: 1\r\nContent-Length2: 1\r\n"
             "X-Transfer-Encoding: x\r\n\r\nhi"),
    0, 0, 0,
    "S 200 OK\nH Content-Lengt|1\nH Content-Length2|1\n"
    "H X-Transfer-Encoding|x\n.\nB hi"
  },

  /* Lengths and encodings */

  {
    "length-twice", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 2\r\ncontent-length:02\r\n\r\nhi"),
    0, 0, 0,
    "S 200 OK\nH Content-Length|2\nH content-length|02\n.\nB hi\nE\n"
  },
  {
    "length-two", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 2\r\nContent-Length: 3\r\n\r\nhi"),
    -EPROTO, -EPROTO, 4,
    "S 200 OK\nH Content-Length|2\n"
  },
  {
    "length-then-chunked", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 2\r\nTransfer-Encoding: chunked\r\n"
             "\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\nH Content-Length|2\n"
  },
  {
    "chunked-then-length", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: chunked\r\nContent-Length: 0\r\n"
             "\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\nH Transfer-Encoding|chunked\n"
  },
  {
    "chunked-twice", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: chunked\r\n"
             "Transfer-Encoding: chunked\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\nH Transfer-Encoding|chunked\n"
  },
  {
    "encoding-gzip", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: gzip, chunked\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "encoding-more", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: chunked, gzip\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "encoding-deflate", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: deflate\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "encoding-almost", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: chunkee\r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "encoding-empty", 0,
    WCT_DATA(WCT_OK
             "Transfer-Encoding: \r\n\r\n"),
    -EPROTO, -EPROTO, 2,
    "S 200 OK\n"
  },
  {
    "length-empty", 0,
    WCT_DATA(WCT_OK
             "Content-Length: \r\n\r\n"),
    -EINVAL, -EINVAL, 2,
    "S 200 OK\n"
  },
  {
    "length-minus", 0,
    WCT_DATA(WCT_OK
             "Content-Length: -1\r\n\r\n"),
    -EINVAL, -EINVAL, 2,
    "S 200 OK\n"
  },
  {
    "length-plus", 0,
    WCT_DATA(WCT_OK
             "Content-Length: +1\r\n\r\n"),
    -EINVAL, -EINVAL, 2,
    "S 200 OK\n"
  },
  {
    "length-too-large", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 19000000000000000000\r\n\r\n"),
    -ERANGE, -ERANGE, 2,
    "S 200 OK\n"
  },
  {
    "length-hex", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 1a\r\n\r\n"),
    -EINVAL, -EINVAL, 2,
    "S 200 OK\n"
  },
  {
    "length-list", 0,
    WCT_DATA(WCT_OK
             "Content-Length: 2, 2\r\n\r\n"),
    -EINVAL, -EINVAL, 2,
    "S 200 OK\n"
  },

  /* Chunks that are wrong */

  {
    "chunk-size-empty", 0,
    WCT_DATA(WCT_CHUNKED
             "\r\n"),
    -EPROTO, -EPROTO, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-only-lf", 0,
    WCT_DATA(WCT_CHUNKED
             "\n"),
    -EPROTO, -EPROTO, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-5-lf", 0,
    WCT_DATA(WCT_CHUNKED
             "5\n"),
    -EPROTO, -EPROTO, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-space", 0,
    WCT_DATA(WCT_CHUNKED
             " 1\r\n"),
    -EINVAL, -EINVAL, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-minus", 0,
    WCT_DATA(WCT_CHUNKED
             "-1\r\n"),
    -EINVAL, -EINVAL, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-0x", 0,
    WCT_DATA(WCT_CHUNKED
             "0x5\r\n"),
    -EINVAL, -EINVAL, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-g", 0,
    WCT_DATA(WCT_CHUNKED
             "1g\r\n"),
    -EINVAL, -EINVAL, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-two", 0,
    WCT_DATA(WCT_CHUNKED
             "1 1\r\n"),
    -EINVAL, -EINVAL, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-size-only-extension", 0,
    WCT_DATA(WCT_CHUNKED
             ";a\r\n"),
    -EINVAL, -EINVAL, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-end-text", 0,
    WCT_DATA(WCT_CHUNKED
             "2\r\nhixx\r\n"),
    -EPROTO, -EPROTO, 3,
    WCT_TCHUNKED
    "B hi"
  },
  {
    "chunk-end-only-lf", 0,
    WCT_DATA(WCT_CHUNKED
             "2\r\nhi\n"),
    -EPROTO, -EPROTO, 0,
    WCT_TCHUNKED
    "B hi"
  },
  {
    "chunk-end-only-cr", 0,
    WCT_DATA(WCT_CHUNKED
             "2\r\nhi\r0"),
    -EPROTO, -EPROTO, 0,
    WCT_TCHUNKED
    "B hi"
  },
  {
    "chunk-cut-data", 0,
    WCT_DATA(WCT_CHUNKED
             "3\r\nhi"),
    0, -ECONNABORTED, 0,
    WCT_TCHUNKED
    "B hi"
  },
  {
    "chunk-cut-end", 0,
    WCT_DATA(WCT_CHUNKED
             "2\r\nhi\r"),
    0, -ECONNABORTED, 0,
    WCT_TCHUNKED
    "B hi"
  },
  {
    "chunk-cut-size", 0,
    WCT_DATA(WCT_CHUNKED
             "2\r\nhi\r\n"),
    0, -ECONNABORTED, 0,
    WCT_TCHUNKED
    "B hi"
  },
  {
    "chunk-cut-trailer", 0,
    WCT_DATA(WCT_CHUNKED
             "0\r\nX: 1\r\n"),
    0, -ECONNABORTED, 0,
    WCT_TCHUNKED
  },
  {
    "chunk-trailer-only-lf", 0,
    WCT_DATA(WCT_CHUNKED
             "0\r\nX: 1\n"),
    -EPROTO, -EPROTO, 0,
    WCT_TCHUNKED
  },
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_trace_add
 ****************************************************************************/

static void wct_trace_add(FAR struct wct_trace_s *t, FAR const char *data,
                          size_t len)
{
  size_t i;

  for (i = 0; i < len; i++)
    {
      if (t->len + 1 < sizeof(t->text))
        {
          t->text[t->len] = data[i];
        }

      t->len++;
      t->hash = (t->hash ^ (uint8_t)data[i]) * 16777619;
    }
}

/****************************************************************************
 * Name: wct_trace_event
 *
 * Description:
 *   Check what is always true for an event, and add it to the trace.
 *
 ****************************************************************************/

static void wct_trace_event(FAR struct wct_trace_s *t,
                            FAR const struct webclient_event_s *ev,
                            FAR const char *data, size_t len)
{
  char status[8];

  if (t->last == 'B' && ev->type != WEBCLIENT_EVENT_BODY)
    {
      wct_trace_add(t, "\n", 1);
    }

  switch (ev->type)
    {
      case WEBCLIENT_EVENT_STATUS:
        assert_int_equal(t->last, 0);
        assert_in_range(ev->status, 100, 999);
        assert_int_equal(strlen(ev->data), ev->len);
        assert_int_equal(strncmp(ev->data, "HTTP/1.", 7), 0);
        assert_ptr_equal(ev->value + ev->valuelen, ev->data + ev->len);
        snprintf(status, sizeof(status), "S %u ", ev->status);
        wct_trace_add(t, status, strlen(status));
        wct_trace_add(t, ev->value, ev->valuelen);
        wct_trace_add(t, "\n", 1);
        t->last = 'S';
        break;

      case WEBCLIENT_EVENT_HEADER:
        assert_true(t->last == 'S' || t->last == 'H');
        assert_int_equal(strlen(ev->data), ev->len);
        assert_true(ev->len < CONFIG_WEBCLIENT_MAXHTTPLINE);
        assert_int_equal(ev->data[ev->namelen], ':');
        assert_true(ev->value > ev->data + ev->namelen);
        assert_true(ev->value + ev->valuelen <= ev->data + ev->len);
        assert_null(memchr(ev->data, '\r', ev->len));
        assert_null(memchr(ev->data, '\n', ev->len));
        wct_trace_add(t, ev->truncated ? "h " : "H ", 2);
        wct_trace_add(t, ev->data, ev->namelen);
        wct_trace_add(t, "|", 1);
        wct_trace_add(t, ev->value, ev->valuelen);
        wct_trace_add(t, "\n", 1);
        t->last = 'H';
        break;

      case WEBCLIENT_EVENT_HEADERS_END:
        assert_true(t->last == 'S' || t->last == 'H');
        wct_trace_add(t, ".\n", 2);
        t->last = '.';
        break;

      case WEBCLIENT_EVENT_BODY:
        assert_true(t->last == '.' || t->last == 'B');
        assert_true(ev->len > 0);
        assert_true(ev->data >= data && ev->data + ev->len <= data + len);
        if (t->last != 'B')
          {
            wct_trace_add(t, "B ", 2);
          }

        wct_trace_add(t, ev->data, ev->len);
        t->nbody += ev->len;
        t->last = 'B';
        break;

      case WEBCLIENT_EVENT_END:
        assert_true(t->last == '.' || t->last == 'B');
        wct_trace_add(t, "E\n", 2);
        t->last = 'E';
        break;

      default:
        fail();
        break;
    }
}

/****************************************************************************
 * Name: wct_trace_feed
 *
 * Description:
 *   Give one piece of an answer to the parser, as the library does.  The
 *   piece is a copy of exactly its size, so that a sanitizer sees each read
 *   behind it.
 *
 ****************************************************************************/

static void wct_trace_feed(FAR struct wct_trace_s *t,
                           FAR struct webclient_parser_s *p,
                           FAR const char *data, size_t len)
{
  struct webclient_event_s ev;
  FAR char *piece;
  size_t offset = 0;
  size_t used;

  if (t->error != 0 || t->last == 'E')
    {
      return;
    }

  piece = malloc(len + (len == 0));
  assert_non_null(piece);
  memcpy(piece, data, len);

  do
    {
      used     = SIZE_MAX;
      t->error = webclient_parser_next(p, piece + offset, len - offset,
                                       &used, &ev);
      assert_true(used <= len - offset);
      offset  += used;
      t->used += used;
      if (t->error != 0)
        {
          assert_true(t->error < 0);
          assert_int_equal(ev.type, WEBCLIENT_EVENT_NONE);
          break;
        }

      if (ev.type == WEBCLIENT_EVENT_NONE)
        {
          assert_int_equal(offset, len);
          break;
        }

      wct_trace_event(t, &ev, piece, len);
    }
  while (ev.type != WEBCLIENT_EVENT_END);

  free(piece);
}

/****************************************************************************
 * Name: wct_trace_begin
 ****************************************************************************/

static void wct_trace_begin(FAR struct wct_trace_s *t,
                            FAR struct webclient_parser_s *p,
                            unsigned int flags)
{
  memset(t, 0, sizeof(*t));
  webclient_parser_init(p, flags);
  wct_trace_feed(t, p, "", 0);
  assert_int_equal(t->len, 0);
}

/****************************************************************************
 * Name: wct_trace_all
 *
 * Description:
 *   Parse a complete answer in pieces of one size, 0: in one piece.
 *
 ****************************************************************************/

static void wct_trace_all(FAR struct wct_trace_s *t,
                          FAR struct webclient_parser_s *p,
                          unsigned int flags, FAR const char *data,
                          size_t len, size_t piece)
{
  size_t offset;
  size_t n;

  wct_trace_begin(t, p, flags);
  for (offset = 0; offset < len; offset += n)
    {
      n = len - offset;
      if (piece != 0 && n > piece)
        {
          n = piece;
        }

      wct_trace_feed(t, p, data + offset, n);
    }
}

/****************************************************************************
 * Name: wct_all_splits
 *
 * Description:
 *   Show that no way to split an answer changes the result.
 *
 *   For each part of it, from byte i to byte j: a parser that got the bytes
 *   before i one by one gets the part at once.  It must then have the same
 *   state and the same events as one that got also the part byte by byte.
 *   Each way to split the answer is a row of such parts, so all of them have
 *   the result of the single bytes.  Without CONFIG_TESTING_WEBCLIENT_FULL
 *   there are only some of the parts.
 *
 ****************************************************************************/

static void wct_all_splits(unsigned int flags, FAR const char *data,
                           size_t len)
{
  FAR struct webclient_parser_s *begin = &g_work->begin;
  FAR struct webclient_parser_s *bytes = &g_work->bytes;
  FAR struct webclient_parser_s *part = &g_work->part;
  FAR struct wct_trace_s *tbegin = &g_work->tbegin;
  FAR struct wct_trace_s *tbytes = &g_work->tbytes;
  FAR struct wct_trace_s *tpart = &g_work->tpart;
  size_t i;
  size_t j;

  wct_trace_begin(tbegin, begin, flags);
  for (i = 0; i < len && tbegin->error == 0 && tbegin->last != 'E'; i++)
    {
      memcpy(bytes, begin, sizeof(*begin));
      memcpy(tbytes, tbegin, sizeof(*tbegin));
      for (j = i + 1; j <= len && i % WCT_STEP(8) == 0; j++)
        {
          wct_trace_feed(tbytes, bytes, data + j - 1, 1);
          if (j < len && j % WCT_STEP(5) != 0)
            {
              continue;
            }

          memcpy(part, begin, sizeof(*begin));
          memcpy(tpart, tbegin, sizeof(*tbegin));
          wct_trace_feed(tpart, part, data + i, j - i);
          if (memcmp(part, bytes, sizeof(*part)) != 0 ||
              memcmp(tpart, tbytes, sizeof(*tpart)) != 0)
            {
              print_message("bytes %zu to %zu: %d, %zu used, not %d, %zu\n",
                            i, j, tpart->error, tpart->used, tbytes->error,
                            tbytes->used);
              fail();
            }
        }

      wct_trace_feed(tbegin, begin, data + i, 1);
    }
}

/****************************************************************************
 * Name: test_parse
 *
 * Description:
 *   One line of the table
 *
 ****************************************************************************/

static void test_parse(FAR void **state)
{
  FAR const struct wct_parse_s *c = *state;
  FAR struct webclient_parser_s *p = &g_work->p;
  FAR struct wct_trace_s *t = &g_work->t;

  wct_trace_all(t, p, c->flags, c->data, c->len, 0);
  assert_string_equal(t->text, c->trace);
  assert_int_equal(t->error, c->error);
  assert_int_equal(webclient_parser_eof(p), c->eof);
  assert_int_equal(c->len - t->used, c->left);
  wct_all_splits(c->flags, c->data, c->len);
}

/****************************************************************************
 * Name: test_parse_changed
 *
 * Description:
 *   Each answer of the table, with each byte (or, without
 *   CONFIG_TESTING_WEBCLIENT_FULL, some bytes) replaced, removed or doubled.
 *   There is no expected result, but what is always true is checked, and
 *   that the pieces do not matter.
 *
 ****************************************************************************/

static void test_parse_changed(FAR void **state)
{
  static const char bytes[] = "\0\r\n \t:;0fg-\xff";
  const size_t nbytes = sizeof(bytes) - 1;
  FAR struct webclient_parser_s *p = &g_work->p;
  FAR struct wct_trace_s *one = &g_work->one;
  FAR struct wct_trace_s *t = &g_work->t;
  FAR char *data;
  size_t newlen;
  size_t len;
  size_t i;
  size_t k;
  int c;

  for (c = 0; c < nitems(g_parses); c++)
    {
      len  = g_parses[c].len;
      data = malloc(len + 1);
      assert_non_null(data);
      for (i = c % WCT_STEP(16); i < len; i += WCT_STEP(16))
        {
          for (k = 0; k < nbytes + 2; k++)
            {
              newlen = len;
              memcpy(data, g_parses[c].data, len);
              if (k < nbytes)
                {
                  data[i] = bytes[k];
                }
              else if (k == nbytes)
                {
                  newlen = len - 1;
                  memmove(data + i, data + i + 1, len - i - 1);
                }
              else
                {
                  newlen = len + 1;
                  memmove(data + i + 1, data + i, len - i);
                }

              wct_trace_all(one, p, g_parses[c].flags, data, newlen, 1);
              wct_trace_all(t, p, g_parses[c].flags, data, newlen, 0);
              assert_memory_equal(t, one, sizeof(*t));
              wct_trace_all(t, p, g_parses[c].flags, data, newlen, 7);
              assert_memory_equal(t, one, sizeof(*t));
            }
        }

      free(data);
    }
}

/****************************************************************************
 * Name: test_parse_pieces
 *
 * Description:
 *   A long answer with everything, in pieces of each size.
 *
 ****************************************************************************/

static void test_parse_pieces(FAR void **state)
{
  static const char begin[] =
    "HTTP/1.1 100 Continue\r\n\r\n"
    WCT_OK
    "Transfer-Encoding: chunked\r\n"
    "X-Long: ";

  static const char end[] =
    "\r\nX: 1\r\n 2\r\n\r\n"
    "3;x=y\r\nabc\r\n12\r\ndefghijklmnopqrstu\r\n5\r\nvwxyz\r\n"
    "0\r\nX-End: 1\r\n\r\nmore";

  size_t len = sizeof(begin) - 1 + 2 * CONFIG_WEBCLIENT_MAXHTTPLINE +
               sizeof(end) - 1;
  FAR struct webclient_parser_s *p = &g_work->p;
  FAR struct wct_trace_s *one = &g_work->one;
  FAR struct wct_trace_s *t = &g_work->t;
  FAR char *data = malloc(len);
  size_t piece;

  assert_non_null(data);
  memset(data, 'v', len);
  memcpy(data, begin, sizeof(begin) - 1);
  memcpy(data + len - sizeof(end) + 1, end, sizeof(end) - 1);

  wct_trace_all(one, p, 0, data, len, 1);
  assert_int_equal(one->error, 0);
  assert_int_equal(one->last, 'E');
  assert_int_equal(one->used, len - 4);
  assert_int_equal(one->nbody, 26);
  for (piece = 0; piece <= len; piece = wct_next_length(piece))
    {
      wct_trace_all(t, p, 0, data, len, piece);
      assert_memory_equal(t, one, sizeof(*t));
    }

  free(data);
}

/****************************************************************************
 * Name: wct_long_line
 *
 * Description:
 *   Parse an answer with one line that is filled to a length.
 *
 * Input Parameters:
 *   t       - The result
 *   before  - What comes before the line
 *   line    - The begin of the line
 *   fill    - The byte that fills it
 *   linelen - The length of the line, without CR LF
 *   last    - The end of the line, also a part of its length
 *   after   - What comes after the line, with its CR LF
 *
 ****************************************************************************/

static void wct_long_line(FAR struct wct_trace_s *t, FAR const char *before,
                          FAR const char *line, char fill, size_t linelen,
                          FAR const char *last, FAR const char *after)
{
  size_t len = strlen(before) + linelen + strlen(after);
  FAR char *data = malloc(len + 1);
  FAR struct webclient_parser_s *p = &g_work->line;
  FAR struct wct_trace_s *one = &g_work->one;

  assert_non_null(data);
  assert_true(strlen(line) + strlen(last) <= linelen);
  memset(data, fill, len);
  memcpy(data, before, strlen(before));
  memcpy(data + strlen(before), line, strlen(line));
  memcpy(data + strlen(before) + linelen - strlen(last), last,
         strlen(last));
  memcpy(data + strlen(before) + linelen, after, strlen(after) + 1);

  wct_trace_all(t, p, 0, data, len, 0);
  wct_trace_all(one, p, 0, data, len, 1);
  assert_memory_equal(t, one, sizeof(*one));
  free(data);
}

/****************************************************************************
 * Name: test_parse_line_lengths
 *
 * Description:
 *   Each kind of line, with a length around the limit
 *
 ****************************************************************************/

static void test_parse_line_lengths(FAR void **state)
{
  FAR struct wct_trace_s *t = &g_work->t;
  FAR char *cut;
  size_t len;
  bool fits;

  for (len = WCT_LONGEST - 1; len <= 2 * WCT_CUT + 2;
       len = wct_next_length(len))
    {
      fits = len <= WCT_LONGEST;

      /* The status: all of it is needed.  With only LF there is one more
       * place.
       */

      wct_long_line(t, "", "HTTP/1.1 200 ", 'x', len, "", "\r\n\r\nhi");
      assert_int_equal(t->error, fits ? 0 : -E2BIG);
      assert_int_equal(t->nbody, fits ? 2 : 0);
      wct_long_line(t, "", "HTTP/1.1 200 ", 'x', len, "", "\n\r\nhi");
      assert_int_equal(t->error, len <= WCT_LONGEST + 1 ? 0 : -E2BIG);

      /* A header line is cut, and what follows is right */

      wct_long_line(t, WCT_OK, "X: ", 'v', len, "", "\r\nY: 1\r\n\r\nhi");
      assert_int_equal(t->error, 0);
      assert_int_equal(t->nbody, 2);
      cut = strstr(t->text, fits ? "\nH X|" : "\nh X|");
      assert_non_null(cut);
      assert_int_equal(strspn(cut + 5, "v"), (fits ? len : WCT_CUT) - 3);
      assert_non_null(strstr(t->text, "\nH Y|1\n"));

      /* But not if the name has no end, or if the value is needed */

      wct_long_line(t, WCT_OK, "", 'n', len, "", "\r\n\r\n");
      assert_int_equal(t->error, fits ? -EPROTO : -E2BIG);
      wct_long_line(t, WCT_OK, "Content-Length:", '0', len, "2",
                    "\r\n\r\nhi!");
      assert_int_equal(t->error, fits ? 0 : -E2BIG);
      assert_int_equal(t->nbody, fits ? 2 : 0);
      wct_long_line(t, WCT_OK, "Transfer-Encoding:", ' ', len, "chunked",
                    "\r\n\r\n2\r\nhi\r\n0\r\n\r\n");
      assert_int_equal(t->error, fits ? 0 : -E2BIG);
      assert_int_equal(t->nbody, fits ? 2 : 0);

      /* The size of a chunk, with zeros, spaces, and an extension */

      wct_long_line(t, WCT_CHUNKED, "", '0', len, "2",
                    "\r\nhi\r\n0\r\n\r\n");
      assert_int_equal(t->error, fits ? 0 : -E2BIG);
      assert_int_equal(t->nbody, fits ? 2 : 0);
      wct_long_line(t, WCT_CHUNKED, "2", ' ', len, "",
                    "\r\nhi\r\n0\r\n\r\n");
      assert_int_equal(t->error, fits ? 0 : -E2BIG);
      wct_long_line(t, WCT_CHUNKED, "2;", 'x', len, "",
                    "\r\nhi\r\n0\r\n\r\n");
      assert_int_equal(t->error, 0);
      assert_int_equal(t->nbody, 2);

      /* After a chunk and after the last one */

      wct_long_line(t, WCT_CHUNKED "2\r\nhi", "", 'x', len, "",
                    "\r\n0\r\n\r\n");
      assert_int_equal(t->error, -EPROTO);
      assert_int_equal(t->nbody, 2);
      wct_long_line(t, WCT_CHUNKED "0\r\n", "", 'x', len, "", "\r\n\r\n");
      assert_int_equal(t->error, 0);
      assert_int_equal(t->last, 'E');

      /* A CR alone is wrong, also behind the cut */

      wct_long_line(t, WCT_OK, "X: ", 'v', len, "\r!", "\r\n\r\n");
      assert_int_equal(t->error, -EPROTO);
    }
}

/****************************************************************************
 * Name: test_parse_header_limit
 *
 * Description:
 *   CONFIG_WEBCLIENT_MAXHEADERS: all the bytes that are not a body
 *
 ****************************************************************************/

static void test_parse_header_limit(FAR void **state)
{
#if CONFIG_WEBCLIENT_MAXHEADERS >= 100 && \
    CONFIG_WEBCLIENT_MAXHEADERS <= 1000000
  static const struct wct_limit_s limits[] =
  {
    { WCT_OK "X: ", 'v', "\r\n\r\n", 0 },
    { "HTTP/1.1 100 x\r\nX: ", 'v', "\r\n\r\n" WCT_OK "\r\n", 0 },
    { WCT_CHUNKED "2;", 'x', "\r\n", sizeof(WCT_CHUNKED) - 1 },
    {
      WCT_CHUNKED "2\r\nhi\r\n2;", 'x', "\r\n",
      sizeof(WCT_CHUNKED "2\r\nhi") - 1
    },
    { WCT_CHUNKED "0\r\n", 't', "\r\n\r\n", sizeof(WCT_CHUNKED) - 1 }
  };

  static const char interim[] = "HTTP/1.1 100 x\r\n\r\n";
  FAR struct webclient_parser_s *p = &g_work->p;
  FAR struct wct_trace_s *t = &g_work->t;
  char piece[64];
  size_t left;
  size_t len;
  int more;
  int i;

  for (i = 0; i < nitems(limits); i++)
    {
      FAR const struct wct_limit_s *l = &limits[i];

      for (more = -1; more <= 1; more++)
        {
          wct_trace_begin(t, p, 0);
          wct_trace_feed(t, p, l->begin, strlen(l->begin));
          memset(piece, l->fill, sizeof(piece));
          for (left = l->before + CONFIG_WEBCLIENT_MAXHEADERS + more -
                      strlen(l->begin) - strlen(l->end);
               left > 0; left -= len)
            {
              len = MIN(left, sizeof(piece));
              wct_trace_feed(t, p, piece, len);
            }

          assert_int_equal(t->error, 0);
          wct_trace_feed(t, p, l->end, strlen(l->end));
          assert_int_equal(t->error, more > 0 ? -E2BIG : 0);
          assert_int_equal(t->used, l->before + CONFIG_WEBCLIENT_MAXHEADERS +
                                   more);
        }
    }

  /* Answers with 1xx, and never a final one */

  wct_trace_begin(t, p, 0);
  for (i = 0; i <= CONFIG_WEBCLIENT_MAXHEADERS / strlen(interim); i++)
    {
      assert_int_equal(t->error, 0);
      wct_trace_feed(t, p, interim, strlen(interim));
    }

  assert_int_equal(t->error, -E2BIG);
  assert_int_equal(t->used, CONFIG_WEBCLIENT_MAXHEADERS + 1);

  /* The body is not counted */

  wct_trace_begin(t, p, 0);
  wct_trace_feed(t, p, WCT_OK "\r\n", strlen(WCT_OK) + 2);
  memset(piece, 'b', sizeof(piece));
  for (i = 0; i < CONFIG_WEBCLIENT_MAXHEADERS / 32; i++)
    {
      wct_trace_feed(t, p, piece, sizeof(piece));
    }

  assert_int_equal(t->error, 0);
  assert_int_equal(t->nbody, i * sizeof(piece));
#else
  skip();
#endif
}

/****************************************************************************
 * Name: test_parse_numbers
 *
 * Description:
 *   The largest numbers, and larger ones
 *
 ****************************************************************************/

static void test_parse_numbers(FAR void **state)
{
  FAR struct webclient_parser_s *p = &g_work->p;
  FAR struct wct_trace_s *t = &g_work->t;
  char text[128];
  char max[32];
  size_t len;
  int i;

  for (i = 0; i < 3; i++)
    {
      /* The largest number ends with 5: then one more, and one more digit */

      snprintf(max, sizeof(max), "%ju", UINTMAX_MAX);
      len = strlen(max);
      assert_int_equal(max[len - 1], '5');
      if (i == 1)
        {
          max[len - 1] = '6';
        }
      else if (i == 2)
        {
          max[len]     = '0';
          max[len + 1] = '\0';
        }

      snprintf(text, sizeof(text), WCT_OK "Content-Length: %s\r\n\r\nhi",
               max);
      wct_trace_all(t, p, 0, text, strlen(text), 0);
      assert_int_equal(t->error, i == 0 ? 0 : -ERANGE);
      assert_int_equal(t->nbody, i == 0 ? 2 : 0);
      assert_int_equal(webclient_parser_eof(p),
                       i == 0 ? -EPROTO : -ERANGE);

      /* The largest number, then 1 and zeros: one digit more is too large */

      snprintf(max, sizeof(max), "%jX", UINTMAX_MAX);
      len = strlen(max);
      assert_int_equal(len, 2 * sizeof(uintmax_t));
      if (i > 0)
        {
          memset(max, '0', len + 1);
          max[0]           = '1';
          max[len + i - 1] = '\0';
        }

      snprintf(text, sizeof(text), WCT_CHUNKED "%s\r\nhi", max);
      wct_trace_all(t, p, 0, text, strlen(text), 0);
      assert_int_equal(t->error, i == 2 ? -ERANGE : 0);
      assert_int_equal(t->nbody, i == 2 ? 0 : 2);
    }
}

/****************************************************************************
 * Name: test_parse_after_end
 *
 * Description:
 *   After END and after an error the parser uses nothing more.
 *
 ****************************************************************************/

static void test_parse_after_end(FAR void **state)
{
  static const char good[] = WCT_OK "Content-Length: 0\r\n\r\n";
  struct webclient_event_s ev;
  FAR struct webclient_parser_s *p = &g_work->p;
  FAR struct wct_trace_s *t = &g_work->t;
  size_t used;
  int i;

  wct_trace_all(t, p, 0, good, sizeof(good) - 1, 0);
  assert_int_equal(t->last, 'E');
  for (i = 0; i < 2; i++)
    {
      assert_int_equal(webclient_parser_next(p, "HTTP", 4, &used, &ev), 0);
      assert_int_equal(ev.type, WEBCLIENT_EVENT_END);
      assert_int_equal(used, 0);
      assert_int_equal(webclient_parser_next(p, NULL, 0, &used, &ev), 0);
      assert_int_equal(ev.type, WEBCLIENT_EVENT_END);
      assert_int_equal(webclient_parser_eof(p), 0);
    }

  wct_trace_all(t, p, 0, "SSH-2.0\r\n", 9, 0);
  assert_int_equal(t->error, -ECONNABORTED);
  for (i = 0; i < 2; i++)
    {
      assert_int_equal(webclient_parser_next(p, good, 9, &used, &ev),
                       -ECONNABORTED);
      assert_int_equal(ev.type, WEBCLIENT_EVENT_NONE);
      assert_int_equal(used, 0);
      assert_int_equal(webclient_parser_eof(p), -ECONNABORTED);
    }

  /* The same parser for the next answer */

  wct_trace_all(t, p, 0, good, sizeof(good) - 1, 0);
  assert_int_equal(t->last, 'E');
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_unit_tests
 *
 * Description:
 *   The tests of the private functions of the library
 *
 * Returned Value:
 *   The number of tests that failed
 *
 ****************************************************************************/

int wct_unit_tests(void)
{
  static const struct CMUnitTest others[] =
  {
    cmocka_unit_test(test_parse_changed),
    cmocka_unit_test(test_parse_pieces),
    cmocka_unit_test(test_parse_line_lengths),
    cmocka_unit_test(test_parse_header_limit),
    cmocka_unit_test(test_parse_numbers),
    cmocka_unit_test(test_parse_after_end),
  };

  FAR struct CMUnitTest *cases;
  int ret;
  int i;

  g_work = calloc(1, sizeof(*g_work));
  cases  = calloc(nitems(g_parses), sizeof(*cases));
  if (g_work == NULL || cases == NULL)
    {
      free(g_work);
      free(cases);
      return -1;
    }

  for (i = 0; i < nitems(g_parses); i++)
    {
      cases[i].name          = g_parses[i].name;
      cases[i].test_func     = test_parse;
      cases[i].initial_state = (FAR void *)&g_parses[i];
    }

  ret  = _cmocka_run_group_tests("parser answers", cases, nitems(g_parses),
                                 NULL, NULL);
  free(cases);
  ret += cmocka_run_group_tests_name("parser", others, NULL, NULL);
  free(g_work);
  return ret;
}
