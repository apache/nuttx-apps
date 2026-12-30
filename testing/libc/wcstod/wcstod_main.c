/****************************************************************************
 * apps/testing/libc/wcstod/wcstod_main.c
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

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NCASES (sizeof(g_cases) / sizeof(g_cases[0]))

/* The same text as a wide and as a narrow string */

#define CASE(s, n) { L##s, s, n }

/* Equal, with the same sign for zero, or both not a number */

#define SAME(a, b) (isnan(b) ? isnan(a) : \
                    ((a) == (b) && !signbit(a) == !signbit(b)))

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct wcstod_case_s
{
  FAR const wchar_t *wcs;     /* The input */
  FAR const char *str;        /* The same input for strtod() */
  int end;                    /* The expected end, in characters */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct wcstod_case_s g_cases[] =
{
  CASE("123", 3),
  CASE("123abc", 3),
  CASE("1.5xyz", 3),
  CASE("-2.25", 5),
  CASE("+7", 2),
  CASE(" \t\n0.5", 6),
  CASE(".5", 2),
  CASE("5.", 2),
  CASE("1.2.3", 3),
  CASE("1e3", 3),
  CASE("1.5E-2z", 6),
  CASE("1e", 1),
  CASE("1e+", 1),
  CASE("0x1.8p1", 7),
  CASE("0X1Fp-2", 7),
  CASE("0x", 1),
  CASE("inf", 3),
  CASE("-INFINITY", 9),
  CASE("nan", 3),
  CASE("1e400", 5),
  CASE("-1e400", 6),
  CASE("1e-400", 6),
  CASE("0", 1),
  CASE("-0", 2),
  CASE("", 0),
  CASE("abc", 0),
  CASE("  -", 0),
  CASE(".", 0),
  CASE("e5", 0),
  CASE("0.1234567890123456789012345678901234567890123456", 48),
  CASE("0.12345678901234567890123456789012345678901234567", 49),
  CASE("00000000000000000000000000000000000000000000000000000000000012.5x",
       64),

  /* A character that is not ASCII ends the number */

  {
    L"1.5\x0661", "1.5", 3
  }
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int report(FAR const char *name, FAR const struct wcstod_case_s *tc,
                  bool same, FAR const wchar_t *end, int err, int experr)
{
  int len = end == NULL ? -1 : (int)(end - tc->wcs);

  if (!same || len != tc->end || err != experr)
    {
      printf("FAIL: %s(\"%s\"): %s value, end %d errno %d, "
             "expected end %d errno %d\n", name, tc->str,
             same ? "right" : "wrong", len, err, tc->end, experr);
      return 1;
    }

  return 0;
}

#ifdef CONFIG_HAVE_FLOAT
static int check_wcstof(FAR const struct wcstod_case_s *tc)
{
  FAR wchar_t *end = NULL;
  float expected;
  float value;
  int experr;
  int err;

  errno    = 0;
  expected = strtof(tc->str, NULL);
  experr   = errno;

  errno    = 0;
  value    = wcstof(tc->wcs, &end);
  err      = errno;

  return report("wcstof", tc, SAME(value, expected), end, err, experr);
}
#endif

#ifdef CONFIG_HAVE_DOUBLE
static int check_wcstod(FAR const struct wcstod_case_s *tc)
{
  FAR wchar_t *end = NULL;
  double expected;
  double value;
  int experr;
  int err;

  errno    = 0;
  expected = strtod(tc->str, NULL);
  experr   = errno;

  errno    = 0;
  value    = wcstod(tc->wcs, &end);
  err      = errno;

  return report("wcstod", tc, SAME(value, expected), end, err, experr);
}
#endif

#ifdef CONFIG_HAVE_LONG_DOUBLE
static int check_wcstold(FAR const struct wcstod_case_s *tc)
{
  FAR wchar_t *end = NULL;
  long double expected;
  long double value;
  int experr;
  int err;

  errno    = 0;
  expected = strtold(tc->str, NULL);
  experr   = errno;

  errno    = 0;
  value    = wcstold(tc->wcs, &end);
  err      = errno;

  return report("wcstold", tc, SAME(value, expected), end, err, experr);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int nchecks = 0;
  int nerrors = 0;
  size_t i;

  for (i = 0; i < NCASES; i++)
    {
#ifdef CONFIG_HAVE_FLOAT
      nerrors += check_wcstof(&g_cases[i]);
      nchecks++;
#endif
#ifdef CONFIG_HAVE_DOUBLE
      nerrors += check_wcstod(&g_cases[i]);
      nchecks++;
#endif
#ifdef CONFIG_HAVE_LONG_DOUBLE
      nerrors += check_wcstold(&g_cases[i]);
      nchecks++;
#endif
    }

  printf("wcstod: %d checks, %d errors\n", nchecks, nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
