/****************************************************************************
 * apps/testing/ostest/libc_strto.c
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

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "ostest.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int check_case(FAR const char *name, bool ok)
{
  printf("strto_test: %s: %s\n", name, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int strto_test(void)
{
  static FAR const char * const noconv[] =
    {
      "   ",
      "  -",
      "  xyz"
    };

  static FAR const char * const bad_strtoll[] =
    {
      "--5",
      "-+5",
      "- 5",
      "   ",
      "  -x"
    };

  unsigned long value;
  unsigned long long ullval;
  long long llval;
  unsigned int uval;
  int ival;
  int n1;
  int n2;
  int errors = 0;
  bool ok;
  size_t i;
  char input[3];
  char *endptr;
  int base;
  FAR const char *s;

  /* Verify the largest lower- and upper-case digit and a positional value
   * in every supported explicit base.
   */

  input[1] = '!';
  input[2] = '\0';
  for (base = 2; base <= 36; base++)
    {
      input[0] = base <= 10 ? '0' + base - 1 : 'a' + base - 11;
      errno = 0;
      value = strtoul(input, &endptr, base);
      ASSERT(value == (unsigned long)base - 1);
      ASSERT(endptr == input + 1);
      ASSERT(errno == 0);

      if (base > 10)
        {
          input[0] = 'A' + base - 11;
          errno = 0;
          value = strtoul(input, &endptr, base);
          ASSERT(value == (unsigned long)base - 1);
          ASSERT(endptr == input + 1);
          ASSERT(errno == 0);
        }

      errno = 0;
      value = strtoul("10!", &endptr, base);
      ASSERT(value == (unsigned long)base);
      ASSERT(*endptr == '!');
      ASSERT(errno == 0);
    }

  /* All public integer conversion interfaces share this base validation. */

  errno = 0;
  ASSERT(strtol("z!", &endptr, 36) == 35);
  ASSERT(*endptr == '!');
  ASSERT(errno == 0);

  errno = 0;
  ASSERT(strtoul("z!", &endptr, 36) == 35);
  ASSERT(*endptr == '!');
  ASSERT(errno == 0);

  errno = 0;
  ASSERT(strtoll("z!", &endptr, 36) == 35);
  ASSERT(*endptr == '!');
  ASSERT(errno == 0);

  errno = 0;
  ASSERT(strtoull("z!", &endptr, 36) == 35);
  ASSERT(*endptr == '!');
  ASSERT(errno == 0);

  errno = 0;
  ASSERT(strtoimax("z!", &endptr, 36) == 35);
  ASSERT(*endptr == '!');
  ASSERT(errno == 0);

  errno = 0;
  ASSERT(strtoumax("z!", &endptr, 36) == 35);
  ASSERT(*endptr == '!');
  ASSERT(errno == 0);

  /* Bases outside the supported range remain invalid. */

  errno = 0;
  ASSERT(strtoul("10", &endptr, 1) == 0);
  ASSERT(errno == EINVAL);

  errno = 0;
  ASSERT(strtoul("10", &endptr, 37) == 0);
  ASSERT(errno == EINVAL);

  /* Regression: leading '0' in base 0 must be parsed as octal (C17
   * 7.22.1.4p3, 6.4.4.1), so "08" converts '0' and stops at '8'.
   */

  s = "08";
  errno = 0;
  value = strtoul(s, &endptr, 0);
  errors += check_case("base0_octal_08",
                       value == 0 && endptr == s + 1 &&
                       *endptr == '8' && errno == 0);

  /* Regression: vscanf must reject a partial "0x" prefix without hex
   * digits as a matching failure (C17 7.21.6.2p10).
   */

  uval = 0xdeadbeefu;
  ival = -1;
  n1 = sscanf("0x", "%x", &uval);
  n2 = sscanf("0x", "%i", &ival);
  errors += check_case("vscanf_partial_hex_0x",
                       n1 == 0 && uval == 0xdeadbeefu &&
                       n2 == 0 && ival == -1);

  /* Regression: strtoull must store original nptr in *endptr when no
   * conversion is performed (C17 7.22.1.4p7).
   */

  ok = true;
  for (i = 0; i < sizeof(noconv) / sizeof(noconv[0]); i++)
    {
      s = noconv[i];
      errno = 0;
      ullval = strtoull(s, &endptr, 10);
      if (ullval != 0 || endptr != s || errno != 0)
        {
          ok = false;
        }
    }

  errors += check_case("strtoull_noconv_endptr", ok);

  /* Regression: strtoll must not accept a second sign or whitespace
   * after a sign and must restore *endptr to nptr on no conversion
   * (C17 7.22.1.4p3, p4, p7).
   */

  ok = true;
  for (i = 0; i < sizeof(bad_strtoll) / sizeof(bad_strtoll[0]); i++)
    {
      s = bad_strtoll[i];
      errno = 0;
      llval = strtoll(s, &endptr, 10);
      if (llval != 0 || endptr != s || errno != 0)
        {
          ok = false;
        }
    }

  errors += check_case("strtoll_nptr_and_signs", ok);

  ASSERT(errors == 0);
  return OK;
}
