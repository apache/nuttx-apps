/****************************************************************************
 * apps/testing/libc/wcsftime/wcsftime_main.c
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NCASES(a) (sizeof(a) / sizeof((a)[0]))
#define BUFLEN    64

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct wide_case_s
{
  FAR const wchar_t *format;  /* The format */
  size_t maxsize;             /* The buffer size, in wide characters */
  size_t ret;                 /* The expected return value */
  FAR const wchar_t *expect;  /* The expected result, if ret is not 0 */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Formats that are checked against strftime() */

static FAR const char *g_formats[] =
{
  "%a %A %b %B %h",
  "%d %e %H %I %j %m %M %S",
  "%p %y %Y %C",
  "%c",
  "%x %X",
  "%D %F %R %T",
  "%u %w %U %W %V %g %G",
  "%n%t%%",
  "%Ec %Ey %Od %OH",
  "plain text",
  "x%Yx%mx%dx",
};

/* Cases with no narrow equivalent: wide characters in the format and the
 * buffer size counted in wide characters.
 */

static const struct wide_case_s g_wide_cases[] =
{
  {
    L"\x20ac%Y\x00e9", BUFLEN, 6, L"\x20ac" L"2026\x00e9"
  },
  {
    L"%Y", 5, 4, L"2026"
  },
  {
    L"%Y", 4, 0, NULL
  },
  {
    L"abc", 4, 3, L"abc"
  },
  {
    L"abc", 3, 0, NULL
  },
  {
    L"\x20ac", 1, 0, NULL
  },
  {
    L"", BUFLEN, 0, NULL
  },
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  wchar_t wformat[BUFLEN];
  wchar_t wbuf[BUFLEN];
  char buf[BUFLEN];
  struct tm tm;
  int nchecks = 0;
  int nerrors = 0;
  size_t wret;
  size_t ret;
  size_t i;
  size_t j;

  /* Wednesday 30 December 2026, 23:05:09 */

  memset(&tm, 0, sizeof(tm));
  tm.tm_year = 126;
  tm.tm_mon  = 11;
  tm.tm_mday = 30;
  tm.tm_hour = 23;
  tm.tm_min  = 5;
  tm.tm_sec  = 9;
  tm.tm_wday = 3;
  tm.tm_yday = 363;

  for (i = 0; i < NCASES(g_formats); i++)
    {
      for (j = 0; g_formats[i][j] != '\0'; j++)
        {
          wformat[j] = (unsigned char)g_formats[i][j];
        }

      wformat[j] = L'\0';
      ret = strftime(buf, BUFLEN, g_formats[i], &tm);
      wmemset(wbuf, L'#', BUFLEN);
      wret = wcsftime(wbuf, BUFLEN, wformat, &tm);

      for (j = 0; j < ret && wbuf[j] == (unsigned char)buf[j]; j++)
        {
        }

      if (wret != ret || j != ret || wbuf[ret] != L'\0')
        {
          printf("FAIL: case %zu \"%s\": wcsftime returns %zu, strftime "
                 "returns %zu \"%s\", first difference at %zu\n", i,
                 g_formats[i], wret, ret, buf, j);
          nerrors++;
        }

      nchecks++;
    }

  for (i = 0; i < NCASES(g_wide_cases); i++)
    {
      FAR const struct wide_case_s *tc = &g_wide_cases[i];

      wmemset(wbuf, L'#', BUFLEN);
      wret = wcsftime(wbuf, tc->maxsize, tc->format, &tm);
      if (wret != tc->ret ||
          (tc->ret != 0 && wcscmp(wbuf, tc->expect) != 0))
        {
          printf("FAIL: wide case %zu: wcsftime returns %zu, expected "
                 "%zu\n", i, wret, tc->ret);
          nerrors++;
        }

      nchecks++;
    }

  printf("wcsftime: %d checks, %d errors\n", nchecks, nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
