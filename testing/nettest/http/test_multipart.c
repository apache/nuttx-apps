/****************************************************************************
 * apps/testing/nettest/http/test_multipart.c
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

#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cmocka.h>

#include "netutils/http_multipart.h"

#include "test_http.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FORM(s)         "Content-Disposition: form-data; " s "\r\n"
#define FIELD(s)        FORM("name=\"" s "\"") "\r\n"

#define TEST_CASE(f, r) { f, sizeof(f) - 1, r }

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_form_s
{
  FAR const char *form;
  size_t len;
  FAR const char *result;    /* <name|filename>data; $ is the end */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct test_form_s g_forms[] =
{
  TEST_CASE("--b\r\n" FIELD("a") "1\r\n--b--\r\n", "<a>1;$"),
  TEST_CASE("--b\r\n" FIELD("a") "1\r\n--b--", "<a>1;$"),
  TEST_CASE("--b\r\n" FIELD("a") "\r\n--b--\r\nend\r\n--b\r\n", "<a>;$"),
  TEST_CASE("--b \t\r\n" FIELD("a") "1\r\n--b \r\n" FIELD("c")
            "2\r\n--b--\r\n", "<a>1;<c>2;$"),
  TEST_CASE("--b\r\n" FORM("name=\"f\"; filename=\"x y.txt\"")
            "Content-Type: text/plain\r\n\r\nl1\r\nl2\r\n\r\n--b--\r\n",
            "<f|x y.txt>l1\r\nl2\r\n;$"),
  TEST_CASE("--b\r\nX-First: 1\r\ncontent-disposition:form-data ;"
            "FileName=x;name=f\r\n\r\n1\r\n--b--", "<f|x>1;$"),
  TEST_CASE("--b\r\n" FORM("name=\"a;\\\"\\\\\\n\"; filename=\"\"") "\r\n"
            "\r\n--b--", "<a;\"\\\\n|>;$"),
  TEST_CASE("--b\r\n" FORM("name=\"a\"; filename*=UTF-8''b") "\r\n"
            "\r\n--b--", "<a>;$"),

  /* Data that is almost a boundary */

  TEST_CASE("----b-\r\n" FIELD("a")
            "\r\r\n\r\n-\r\n--\r\n---\r\n----b\r\n----b\r-\n----b-"
            "\r\n----b-\r\n" FIELD("c") "--b\r\n----b---",
            "<a>\r\r\n\r\n-\r\n--\r\n---\r\n----b\r\n----b\r-\n----b-;"
            "<c>--b;$"),
  TEST_CASE("--b\r\n" FIELD("a") "\r\r\r\n--b--", "<a>\r\r;$"),

  /* The end is missing */

  TEST_CASE("--b\r\n" FIELD("a") "1\r\n--", "<a>1"),
  TEST_CASE("--b\r\n" FIELD("a") "1\r\n--b-", "<a>1;"),
  TEST_CASE("", ""),

  /* Forms that are not valid */

  TEST_CASE("b\r\n", "!"),
  TEST_CASE("--\r\n", "!"),
  TEST_CASE("\r\n--b\r\n", "!"),
  TEST_CASE("--b\n", "!"),
  TEST_CASE("--b\r\n\r\n1\r\n--b--", "!"),
  TEST_CASE("--b\r\n" FORM("filename=\"x\"") "\r\n", "!"),
  TEST_CASE("--b\r\n" FORM("name=\"a") "\r\n", "!"),
  TEST_CASE("--b\r\n" FORM("name=\"a\\") "\r\n", "!"),
  TEST_CASE("--b\r\n" FORM("name=\"a\"b") "\r\n", "!"),
  TEST_CASE("--b\r\n" FORM("name=a b") "\r\n", "!"),
  TEST_CASE("--b\r\n" FORM("name") "\r\n", "!"),
  TEST_CASE("--b\r\n" FORM("name=a") FORM("name=b") "\r\n", "!"),
  TEST_CASE("--b\r\n" FIELD("a") "1\r\n--bc\r\n", "<a>1;!"),
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_form
 *
 * Description:
 *   Read a form that comes in pieces: the first one, and then all the others
 *   of the same size.  Each one is in memory of its own size.
 *
 ****************************************************************************/

static void test_form(FAR const struct test_form_s *test, size_t first,
                      size_t size, size_t bufsize, FAR char *result)
{
  struct http_multipart_s form;
  enum http_multipart_e type = HTTP_MULTIPART_NONE;
  FAR const char *data;
  FAR char *buffer = malloc(bufsize);
  FAR char *piece;
  size_t pos = 0;
  size_t len;
  size_t start = 0;
  size_t n = 0;

  assert_non_null(buffer);
  http_multipart_init(&form, buffer, bufsize);

  while (pos < test->len && type != HTTP_MULTIPART_ERROR)
    {
      len   = MIN(pos == 0 && first > 0 ? first : size, test->len - pos);
      piece = malloc(len);
      assert_non_null(piece);
      memcpy(piece, &test->form[pos], len);
      pos  += len;
      data  = piece;

      do
        {
          type = http_multipart_read(&form, &data, piece + len);
          switch (type)
            {
              case HTTP_MULTIPART_PART:
                start = n;
                n += sprintf(&result[n], form.filename != NULL ?
                             "<%s|%s>" : "<%s>", form.name, form.filename);
                break;

              case HTTP_MULTIPART_DATA:
                assert_true(form.len > 0);
                memcpy(&result[n], form.data, form.len);
                n += form.len;
                break;

              case HTTP_MULTIPART_PARTEND:
                assert_int_equal(result[start + 1], form.name[0]);
                result[n++] = ';';
                break;

              case HTTP_MULTIPART_END:
                result[n++] = '$';
                break;

              case HTTP_MULTIPART_ERROR:
                result[n++] = '!';
                break;

              default:
                assert_ptr_equal(data, piece + len);
                break;
            }
        }
      while (type != HTTP_MULTIPART_NONE && type != HTTP_MULTIPART_ERROR);

      free(piece);
    }

  free(buffer);
  result[n] = '\0';
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_multipart_forms
 *
 * Description:
 *   The result does not depend on where the form is cut.
 *
 ****************************************************************************/

void test_multipart_forms(FAR void **state)
{
  char result[128];
  size_t i;
  size_t n;

  for (i = 0; i < nitems(g_forms); i++)
    {
      for (n = 1; n <= g_forms[i].len; n++)
        {
          test_form(&g_forms[i], n, g_forms[i].len, 128, result);
          assert_string_equal(result, g_forms[i].result);
          test_form(&g_forms[i], 0, n, 128, result);
          assert_string_equal(result, g_forms[i].result);
        }
    }
}

/****************************************************************************
 * Name: test_multipart_buffer
 *
 * Description:
 *   With any size of the buffer, the form is read or refused.
 *
 ****************************************************************************/

void test_multipart_buffer(FAR void **state)
{
  static const struct test_form_s form =
    TEST_CASE("--boundary\r\n" FORM("name=\"a\"; filename=\"b\"")
              "Content-Type: a/b\r\n\r\n1\r\n--boundary--\r\n", "<a|b>1;$");

  char result[128];
  bool read = false;
  size_t size;

  for (size = 4; size < 128; size++)
    {
      test_form(&form, 0, 5, size, result);
      if (read || result[0] != '!')
        {
          read = true;
          assert_string_equal(result, form.result);
        }
    }

  assert_true(read);
}
