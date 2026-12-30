/****************************************************************************
 * apps/testing/libc/btowc/btowc_main.c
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

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NCASES(a) (sizeof(a) / sizeof((a)[0]))

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct case_s
{
  int first;                  /* Byte converted first, result not checked */
  int c;                      /* Byte to convert */
  wint_t expect;              /* The expected result */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* -1 in first means that c is converted alone.  0xe9 and 0xc3 start a two
 * byte UTF-8 sequence, 0xa9 is a continuation byte.  btowc() has no state,
 * so a byte that starts a sequence must not change the next result.
 */

static const struct case_s g_cases[] =
{
  {
    -1, 'A', L'A'
  },
  {
    -1, '\0', L'\0'
  },
  {
    -1, 0x7f, 0x7f
  },
  {
    -1, EOF, WEOF
  },
  {
    -1, 0x80, WEOF
  },
  {
    -1, 0xe9, WEOF
  },
  {
    -1, 0xff, WEOF
  },
  {
    0xe9, 'f', L'f'
  },
  {
    0xe9, 0xe9, WEOF
  },
  {
    0xc3, 0xa9, WEOF
  },
  {
    0xc3, '\0', L'\0'
  },
  {
    0xff, 'f', L'f'
  },
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int nchecks = 0;
  int nerrors = 0;
  wint_t wc;
  size_t i;

  for (i = 0; i < NCASES(g_cases); i++)
    {
      if (g_cases[i].first >= 0)
        {
          btowc(g_cases[i].first);
        }

      wc = btowc(g_cases[i].c);
      if (wc != g_cases[i].expect)
        {
          printf("FAIL: case %zu: btowc(0x%x) after btowc(%d) gives 0x%lx, "
                 "expected 0x%lx\n", i, g_cases[i].c, g_cases[i].first,
                 (unsigned long)wc, (unsigned long)g_cases[i].expect);
          nerrors++;
        }

      nchecks++;
    }

  printf("btowc: %d checks, %d errors\n", nchecks, nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
