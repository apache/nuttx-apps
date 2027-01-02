/****************************************************************************
 * apps/testing/libc/wctrans/wctrans_main.c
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
#include <wchar.h>
#include <wctype.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NCASES(a) (sizeof(a) / sizeof((a)[0]))

/* Characters up to here are compared with towlower() and towupper() */

#define LAST_CHAR 0x24f

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Names that are not a mapping */

static FAR const char *g_bad_names[] =
{
  "", "lower", "upper", "TOLOWER", "tolower ", "toupperx", "totitle"
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int check(int ok, FAR const char *what, unsigned long c,
                 unsigned long got, unsigned long expect)
{
  if (!ok)
    {
      printf("FAIL: %s 0x%lx: got 0x%lx, expected 0x%lx\n",
             what, c, got, expect);
      return 1;
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  wctrans_t lower = wctrans("tolower");
  wctrans_t upper = wctrans("toupper");
  wint_t got;
  wint_t c;
  int nerrors = 0;
  int nchecks = 0;
  size_t i;

  /* The two names are known and give different mappings */

  if (lower == 0 || upper == 0 || lower == upper)
    {
      printf("FAIL: wctrans(\"tolower\") and wctrans(\"toupper\") "
             "must be two different mappings that are not 0\n");
      nerrors++;
    }

  nchecks++;

  for (i = 0; i < NCASES(g_bad_names); i++)
    {
      if (wctrans(g_bad_names[i]) != 0)
        {
          printf("FAIL: wctrans(\"%s\") is not 0\n", g_bad_names[i]);
          nerrors++;
        }

      nchecks++;
    }

  /* towctrans() gives the same result as towlower() and towupper() */

  for (c = 0; c <= LAST_CHAR; c++)
    {
      got = towctrans(c, lower);
      nerrors += check(got == towlower(c), "towctrans tolower", c, got,
                       towlower(c));
      got = towctrans(c, upper);
      nerrors += check(got == towupper(c), "towctrans toupper", c, got,
                       towupper(c));
      nchecks += 2;
    }

  got = towctrans(WEOF, lower);
  nerrors += check(got == WEOF, "towctrans tolower", WEOF, got, WEOF);
  got = towctrans(WEOF, upper);
  nerrors += check(got == WEOF, "towctrans toupper", WEOF, got, WEOF);
  nchecks += 2;

  /* A few fixed values, so that the test fails if towlower() and
   * towupper() do nothing.
   */

  got = towctrans(L'A', lower);
  nerrors += check(got == L'a', "towctrans tolower", L'A', got, L'a');
  got = towctrans(L'z', upper);
  nerrors += check(got == L'Z', "towctrans toupper", L'z', got, L'Z');
  got = towctrans(L'5', lower);
  nerrors += check(got == L'5', "towctrans tolower", L'5', got, L'5');
  got = towctrans(L'5', upper);
  nerrors += check(got == L'5', "towctrans toupper", L'5', got, L'5');
  nchecks += 4;

  /* 0 is never a mapping and leaves the character as it is */

  got = towctrans(L'A', 0);
  nerrors += check(got == L'A', "towctrans mapping 0", L'A', got, L'A');
  got = towctrans(L'a', 0);
  nerrors += check(got == L'a', "towctrans mapping 0", L'a', got, L'a');
  nchecks += 2;

  printf("wctrans: %d checks, %d errors\n", nchecks, nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
