/****************************************************************************
 * apps/testing/libc/wcstol/wcstol_main.c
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
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NCASES(a) (sizeof(a) / sizeof((a)[0]))

/* Run the wide function and the narrow one on the same input, and compare
 * the value, where the conversion stops and errno.  endptr is not set on
 * EINVAL by every libc, so it starts at the input.
 */

#define COMPARE(wfunc, func, type, fmt, wstr, str, base) \
  do \
    { \
      FAR wchar_t *wend_ = (FAR wchar_t *)(wstr); \
      FAR char *end_ = (FAR char *)(str); \
      type wval_; \
      type val_; \
      int werr_; \
      int err_; \
      errno = 0; \
      wval_ = wfunc((wstr), &wend_, (base)); \
      werr_ = errno; \
      errno = 0; \
      val_ = func((str), &end_, (base)); \
      err_ = errno; \
      if (wval_ != val_ || wend_ - (wstr) != end_ - (str) || \
          werr_ != err_) \
        { \
          printf("FAIL: " #wfunc " case %zu: " fmt " end %d errno %d, " \
                 #func " gives " fmt " %d %d\n", i, wval_, \
                 (int)(wend_ - (wstr)), werr_, val_, \
                 (int)(end_ - (str)), err_); \
          nerrors++; \
        } \
      nchecks++; \
    } \
  while (0)

/* Check a wide input that has no narrow equivalent against a value */

#define EXPECT(wfunc, type, fmt, tc) \
  do \
    { \
      FAR wchar_t *wend_ = (FAR wchar_t *)(tc)->str; \
      type wval_; \
      errno = 0; \
      wval_ = wfunc((tc)->str, &wend_, (tc)->base); \
      if (wval_ != (type)(tc)->value || wend_ - (tc)->str != (tc)->end || \
          errno != 0) \
        { \
          printf("FAIL: " #wfunc " wide case %zu: " fmt " end %d " \
                 "errno %d, expected %d %d 0\n", i, wval_, \
                 (int)(wend_ - (tc)->str), errno, (tc)->value, \
                 (tc)->end); \
          nerrors++; \
        } \
      nchecks++; \
    } \
  while (0)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct case_s
{
  FAR const char *str;        /* The input, ASCII only */
  int base;                   /* The base */
};

struct wide_case_s
{
  FAR const wchar_t *str;     /* The input */
  int base;                   /* The base */
  int value;                  /* The expected value */
  int end;                    /* The expected end, in characters */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct case_s g_cases[] =
{
  {
    "123abc", 10
  },
  {
    " \t\n-42", 10
  },
  {
    "+7", 10
  },
  {
    "0x1F", 16
  },
  {
    "0x1F", 0
  },
  {
    "0755", 0
  },
  {
    "777", 8
  },
  {
    "0x", 0
  },
  {
    "0xg", 16
  },
  {
    "zz", 36
  },
  {
    "101", 2
  },
  {
    "abc", 10
  },
  {
    "-", 10
  },
  {
    "", 10
  },
  {
    "-0", 10
  },
  {
    "-1", 10
  },
  {
    "2147483647", 10
  },
  {
    "2147483648", 10
  },
  {
    "-2147483648", 10
  },
  {
    "-2147483649", 10
  },
  {
    "4294967295", 10
  },
  {
    "4294967296", 10
  },
  {
    "-4294967295", 10
  },
  {
    "-4294967296", 10
  },
  {
    "9223372036854775807", 10
  },
  {
    "9223372036854775808", 10
  },
  {
    "-9223372036854775808", 10
  },
  {
    "-9223372036854775809", 10
  },
  {
    "18446744073709551615", 10
  },
  {
    "18446744073709551616", 10
  },
  {
    "-18446744073709551615", 10
  },
  {
    "-18446744073709551616", 10
  },
  {
    "99999999999999999999999", 10
  },
  {
    "10", 1
  },
  {
    "10", 37
  },
};

static const struct wide_case_s g_wide_cases[] =
{
  {
    L"123abc", 10, 123, 3
  },
  {
    L"12\x0661", 10, 12, 2
  },
  {
    L"\xff11", 10, 0, 0
  },
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  wchar_t wstr[32];
  int nerrors = 0;
  int nchecks = 0;
  size_t i;
  size_t j;

  for (i = 0; i < NCASES(g_cases); i++)
    {
      FAR const struct case_s *tc = &g_cases[i];

      for (j = 0; tc->str[j] != '\0'; j++)
        {
          wstr[j] = (wchar_t)tc->str[j];
        }

      wstr[j] = L'\0';

      COMPARE(wcstol, strtol, long, "%ld", wstr, tc->str, tc->base);
      COMPARE(wcstoul, strtoul, unsigned long, "%lu",
              wstr, tc->str, tc->base);
      COMPARE(wcstoll, strtoll, long long, "%lld",
              wstr, tc->str, tc->base);
      COMPARE(wcstoull, strtoull, unsigned long long, "%llu",
              wstr, tc->str, tc->base);
    }

  for (i = 0; i < NCASES(g_wide_cases); i++)
    {
      FAR const struct wide_case_s *tc = &g_wide_cases[i];

      EXPECT(wcstol, long, "%ld", tc);
      EXPECT(wcstoul, unsigned long, "%lu", tc);
      EXPECT(wcstoll, long long, "%lld", tc);
      EXPECT(wcstoull, unsigned long long, "%llu", tc);
    }

  printf("wcstol: %d checks, %d errors\n", nchecks, nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
