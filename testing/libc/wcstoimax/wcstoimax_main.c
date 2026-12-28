/****************************************************************************
 * apps/testing/libc/wcstoimax/wcstoimax_main.c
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

#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct imax_case_s
{
  FAR const wchar_t *str;     /* The input */
  int base;                   /* The base */
  intmax_t value;             /* The expected value */
  int end;                    /* The expected end, in characters */
  int err;                    /* The expected errno, or 0 */
};

struct umax_case_s
{
  FAR const wchar_t *str;     /* The input */
  int base;                   /* The base */
  uintmax_t value;            /* The expected value */
  int end;                    /* The expected end, in characters */
  int err;                    /* The expected errno, or 0 */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct imax_case_s g_imax_cases[] =
{
  {
    L"123abc", 10, 123, 3, 0
  },
  {
    L" \t\n-42", 10, -42, 6, 0
  },
  {
    L"+7", 10, 7, 2, 0
  },
  {
    L"0x1F", 16, 31, 4, 0
  },
  {
    L"0x1F", 0, 31, 4, 0
  },
  {
    L"0755", 0, 493, 4, 0
  },
  {
    L"0x", 0, 0, 1, 0
  },
  {
    L"zz", 36, 1295, 2, 0
  },
  {
    L"abc", 10, 0, 0, 0
  },
  {
    L"-", 10, 0, 0, 0
  },
  {
    L"12\x0661", 10, 12, 2, 0
  },
  {
    L"\xff11", 10, 0, 0, 0
  },
  {
    L"9223372036854775807", 10, INTMAX_MAX, 19, 0
  },
  {
    L"9223372036854775808", 10, INTMAX_MAX, 19, ERANGE
  },
  {
    L"-9223372036854775808", 10, INTMAX_MIN, 20, 0
  },
  {
    L"-9223372036854775809", 10, INTMAX_MIN, 20, ERANGE
  },
  {
    L"10", 1, 0, 0, EINVAL
  },
};

static const struct umax_case_s g_umax_cases[] =
{
  {
    L"  42xyz", 10, 42, 4, 0
  },
  {
    L"777", 8, 511, 3, 0
  },
  {
    L"-1", 10, UINTMAX_MAX, 2, 0
  },
  {
    L"18446744073709551615", 10, UINTMAX_MAX, 20, 0
  },
  {
    L"18446744073709551616", 10, UINTMAX_MAX, 20, ERANGE
  },
  {
    L"10", 37, 0, 0, EINVAL
  },
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR wchar_t *end;
  intmax_t ival;
  uintmax_t uval;
  int nerrors = 0;
  size_t i;

  for (i = 0; i < sizeof(g_imax_cases) / sizeof(g_imax_cases[0]); i++)
    {
      FAR const struct imax_case_s *tc = &g_imax_cases[i];

      /* endptr is not set on EINVAL by every libc */

      end   = (FAR wchar_t *)tc->str;
      errno = 0;
      ival  = wcstoimax(tc->str, &end, tc->base);

      if (ival != tc->value || end - tc->str != tc->end ||
          errno != tc->err)
        {
          printf("FAIL: wcstoimax %zu: %" PRIdMAX " end %d errno %d, "
                 "expected %" PRIdMAX " %d %d\n", i, ival,
                 (int)(end - tc->str), errno, tc->value, tc->end,
                 tc->err);
          nerrors++;
        }
      else
        {
          printf("PASS: wcstoimax %zu: %" PRIdMAX "\n", i, ival);
        }
    }

  for (i = 0; i < sizeof(g_umax_cases) / sizeof(g_umax_cases[0]); i++)
    {
      FAR const struct umax_case_s *tc = &g_umax_cases[i];

      /* endptr is not set on EINVAL by every libc */

      end   = (FAR wchar_t *)tc->str;
      errno = 0;
      uval  = wcstoumax(tc->str, &end, tc->base);

      if (uval != tc->value || end - tc->str != tc->end ||
          errno != tc->err)
        {
          printf("FAIL: wcstoumax %zu: %" PRIuMAX " end %d errno %d, "
                 "expected %" PRIuMAX " %d %d\n", i, uval,
                 (int)(end - tc->str), errno, tc->value, tc->end,
                 tc->err);
          nerrors++;
        }
      else
        {
          printf("PASS: wcstoumax %zu: %" PRIuMAX "\n", i, uval);
        }
    }

  printf("wcstoimax: %d errors\n", nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
