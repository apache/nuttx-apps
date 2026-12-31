/****************************************************************************
 * apps/testing/libc/mbtowc/mbtowc_main.c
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
#define SENTINEL  ((wchar_t)0x55aa)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct mbtowc_case_s
{
  FAR const char *s;
  size_t n;
  int pass_pwc;
  int expect_ret;
  wchar_t expect_wc;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct mbtowc_case_s g_cases[] =
{
  {
    "A", 1, 1, 1, L'A'
  },
  {
    "A", 1, 0, 1, SENTINEL
  },
  {
    "", 1, 1, 0, L'\0'
  },
  {
    "", 1, 0, 0, SENTINEL
  },
  {
    "A", 0, 1, -1, SENTINEL
  },
  {
    "\xc3\xa9", 2, 1, 2, (wchar_t)0x00e9
  },
  {
    "\xe2\x82\xac", 3, 1, 3, (wchar_t)0x20ac
  },
  {
    "\xf0\x9f\x98\x80", 4, 1, 4, (wchar_t)0x1f600
  },
  {
    "\xc3\xa9", 1, 1, -1, SENTINEL
  },
  {
    "A", 1, 1, 1, L'A'
  },
  {
    "\xe2\x82\xac", 2, 1, -1, SENTINEL
  },
  {
    "B", 1, 1, 1, L'B'
  },
  {
    "\xf0\x9f\x98\x80", 3, 1, -1, SENTINEL
  },
  {
    "C", 1, 1, 1, L'C'
  },
  {
    "\x80", 1, 1, -1, SENTINEL
  },
  {
    "\xc0\xaf", 2, 1, -1, SENTINEL
  },
  {
    "\xed\xa0\x80", 3, 1, -1, SENTINEL
  },
  {
    "\xff", 1, 1, -1, SENTINEL
  },
  {
    "Z", 1, 1, 1, L'Z'
  },
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int nchecks = 0;
  int nerrors = 0;
  wchar_t wc;
  size_t i;
  int ret;

  /* s == NULL queries whether the encoding is state-dependent */

  ret = mbtowc(NULL, NULL, 0);
  if (ret != 0)
    {
      printf("FAIL: mbtowc(NULL, NULL, 0) returned %d, expected 0\n", ret);
      nerrors++;
    }

  nchecks++;

  for (i = 0; i < NCASES(g_cases); i++)
    {
      wc = SENTINEL;
      errno = 0;
      ret = mbtowc(g_cases[i].pass_pwc ? &wc : NULL,
                   g_cases[i].s, g_cases[i].n);
      if (ret != g_cases[i].expect_ret)
        {
          printf("FAIL: case %zu: ret=%d, expected %d\n",
                 i, ret, g_cases[i].expect_ret);
          nerrors++;
        }

      if (ret >= 0 && g_cases[i].pass_pwc && wc != g_cases[i].expect_wc)
        {
          printf("FAIL: case %zu: wc=0x%lx, expected 0x%lx\n",
                 i, (unsigned long)wc,
                 (unsigned long)g_cases[i].expect_wc);
          nerrors++;
        }

      nchecks++;
    }

  /* Verify an incomplete call to mbtowc() also did not corrupt
   * mbrtowc()'s shared default state when ps == NULL.
   */

  ret = mbtowc(&wc, "\xc3", 1);
  if (ret != -1)
    {
      printf("FAIL: truncated prefix ret=%d, expected -1\n", ret);
      nerrors++;
    }

  nchecks++;

  ret = (int)mbrtowc(&wc, "a", 1, NULL);
  if (ret != 1 || wc != L'a')
    {
      printf("FAIL: mbrtowc(..., NULL) after mbtowc truncated returned %d "
             "(wc=0x%lx), expected 1 (0x%lx)\n",
             ret, (unsigned long)wc, (unsigned long)L'a');
      nerrors++;
    }

  nchecks++;

  printf("mbtowc: %d checks, %d errors\n", nchecks, nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
