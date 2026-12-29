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
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NCASES(a) (sizeof(a) / sizeof((a)[0]))

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct wcstol_case_s
{
  FAR const wchar_t *str;     /* The input */
  int base;                   /* The base */
  unsigned long long value;   /* The expected value, converted */
  int end;                    /* The expected end, in characters */
  int err;                    /* The expected errno, or 0 */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* The expected values are those of glibc */

static const struct wcstol_case_s g_wcstol_cases[] =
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
    L"zz", 36, 1295, 2, 0
  },
  {
    L"abc", 10, 0, 0, 0
  },
  {
    L"12\x0661", 10, 12, 2, 0
  },
  {
    L"10", 1, 0, 0, EINVAL
  },
#if LONG_MAX == 2147483647
  {
    L"2147483647", 10, LONG_MAX, 10, 0
  },
  {
    L"2147483648", 10, LONG_MAX, 10, ERANGE
  },
  {
    L"-2147483648", 10, LONG_MIN, 11, 0
  },
  {
    L"-2147483649", 10, LONG_MIN, 11, ERANGE
  },
  {
    L"9223372036854775808", 10, LONG_MAX, 19, ERANGE
  },
#else
  {
    L"9223372036854775807", 10, LONG_MAX, 19, 0
  },
  {
    L"9223372036854775808", 10, LONG_MAX, 19, ERANGE
  },
  {
    L"-9223372036854775808", 10, LONG_MIN, 20, 0
  },
  {
    L"-9223372036854775809", 10, LONG_MIN, 20, ERANGE
  },
#endif
};

static const struct wcstol_case_s g_wcstoll_cases[] =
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
    L"zz", 36, 1295, 2, 0
  },
  {
    L"abc", 10, 0, 0, 0
  },
  {
    L"12\x0661", 10, 12, 2, 0
  },
  {
    L"10", 1, 0, 0, EINVAL
  },
  {
    L"9223372036854775807", 10, LLONG_MAX, 19, 0
  },
  {
    L"9223372036854775808", 10, LLONG_MAX, 19, ERANGE
  },
  {
    L"-9223372036854775808", 10, LLONG_MIN, 20, 0
  },
  {
    L"-9223372036854775809", 10, LLONG_MIN, 20, ERANGE
  },
};

static const struct wcstol_case_s g_wcstoul_cases[] =
{
  {
    L"  42xyz", 10, 42, 4, 0
  },
  {
    L"0xffz", 0, 255, 4, 0
  },
  {
    L"777", 8, 511, 3, 0
  },
  {
    L"-1", 10, ULONG_MAX, 2, 0
  },
  {
    L"xyz", 10, 0, 0, 0
  },
  {
    L"10", 37, 0, 0, EINVAL
  },
#if ULONG_MAX == 4294967295
  {
    L"4294967295", 10, ULONG_MAX, 10, 0
  },
  {
    L"4294967296", 10, ULONG_MAX, 10, ERANGE
  },
  {
    L"-4294967295", 10, 1, 11, 0
  },
  {
    L"-4294967296", 10, ULONG_MAX, 11, ERANGE
  },
  {
    L"18446744073709551616", 10, ULONG_MAX, 20, ERANGE
  },
#else
  {
    L"18446744073709551615", 10, ULONG_MAX, 20, 0
  },
  {
    L"18446744073709551616", 10, ULONG_MAX, 20, ERANGE
  },
  {
    L"-18446744073709551615", 10, 1, 21, 0
  },
  {
    L"-18446744073709551616", 10, ULONG_MAX, 21, ERANGE
  },
#endif
};

static const struct wcstol_case_s g_wcstoull_cases[] =
{
  {
    L"  42xyz", 10, 42, 4, 0
  },
  {
    L"0xffz", 0, 255, 4, 0
  },
  {
    L"777", 8, 511, 3, 0
  },
  {
    L"-1", 10, ULLONG_MAX, 2, 0
  },
  {
    L"xyz", 10, 0, 0, 0
  },
  {
    L"10", 37, 0, 0, EINVAL
  },
  {
    L"18446744073709551615", 10, ULLONG_MAX, 20, 0
  },
  {
    L"18446744073709551616", 10, ULLONG_MAX, 20, ERANGE
  },
  {
    L"-18446744073709551615", 10, 1, 21, 0
  },
  {
    L"-18446744073709551616", 10, ULLONG_MAX, 21, ERANGE
  },
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int check(FAR const char *name, size_t i,
                 FAR const struct wcstol_case_s *tc,
                 unsigned long long value, FAR const wchar_t *end, int err)
{
  if (value != tc->value || end - tc->str != tc->end || err != tc->err)
    {
      printf("FAIL: %s %zu: %lld end %d errno %d, expected %lld %d %d\n",
             name, i, (long long)value, (int)(end - tc->str), err,
             (long long)tc->value, tc->end, tc->err);
      return 1;
    }

  printf("PASS: %s %zu: %lld\n", name, i, (long long)value);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR const struct wcstol_case_s *tc;
  FAR wchar_t *end;
  unsigned long long value;
  int nerrors = 0;
  size_t i;

  /* endptr is not set on EINVAL by every libc, so set it first */

  for (i = 0; i < NCASES(g_wcstol_cases); i++)
    {
      tc    = &g_wcstol_cases[i];
      end   = (FAR wchar_t *)tc->str;
      errno = 0;
      value = wcstol(tc->str, &end, tc->base);
      nerrors += check("wcstol", i, tc, value, end, errno);
    }

  for (i = 0; i < NCASES(g_wcstoll_cases); i++)
    {
      tc    = &g_wcstoll_cases[i];
      end   = (FAR wchar_t *)tc->str;
      errno = 0;
      value = wcstoll(tc->str, &end, tc->base);
      nerrors += check("wcstoll", i, tc, value, end, errno);
    }

  for (i = 0; i < NCASES(g_wcstoul_cases); i++)
    {
      tc    = &g_wcstoul_cases[i];
      end   = (FAR wchar_t *)tc->str;
      errno = 0;
      value = wcstoul(tc->str, &end, tc->base);
      nerrors += check("wcstoul", i, tc, value, end, errno);
    }

  for (i = 0; i < NCASES(g_wcstoull_cases); i++)
    {
      tc    = &g_wcstoull_cases[i];
      end   = (FAR wchar_t *)tc->str;
      errno = 0;
      value = wcstoull(tc->str, &end, tc->base);
      nerrors += check("wcstoull", i, tc, value, end, errno);
    }

  printf("wcstol: %d errors\n", nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
