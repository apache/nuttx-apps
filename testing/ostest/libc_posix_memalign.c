/****************************************************************************
 * apps/testing/ostest/libc_posix_memalign.c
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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ostest.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int check_case(FAR const char *name, bool ok)
{
  printf("posix_memalign_test: %s: %s\n", name, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int posix_memalign_test(void)
{
  FAR void *ptr;
  int ret;
  int errors = 0;
  bool ok;

  /* Invalid alignments return EINVAL and leave *mem and errno unchanged. */

  ptr = (FAR void *)0x1234;
  errno = EAGAIN;
  ret = posix_memalign(&ptr, 0, 64);
  ok = ret == EINVAL && ptr == (FAR void *)0x1234 && errno == EAGAIN;
  errors += check_case("align_zero", ok);

  ptr = (FAR void *)0x1234;
  errno = EAGAIN;
  ret = posix_memalign(&ptr, sizeof(void *) / 2, 64);
  ok = ret == EINVAL && ptr == (FAR void *)0x1234 && errno == EAGAIN;
  errors += check_case("align_pow2_small", ok);

  ptr = (FAR void *)0x1234;
  errno = EAGAIN;
  ret = posix_memalign(&ptr, 3, 64);
  ok = ret == EINVAL && ptr == (FAR void *)0x1234 && errno == EAGAIN;
  errors += check_case("align_not_pow2", ok);

  ptr = (FAR void *)0x1234;
  errno = EAGAIN;
  ret = posix_memalign(&ptr, 3 * sizeof(void *), 64);
  ok = ret == EINVAL && ptr == (FAR void *)0x1234 && errno == EAGAIN;
  errors += check_case("align_multiple", ok);

  /* ENOMEM leaves *mem and errno unchanged. */

  ptr = (FAR void *)0x5678;
  errno = EAGAIN;
  ret = posix_memalign(&ptr, 64, SIZE_MAX);
  ok = ret == ENOMEM && ptr == (FAR void *)0x5678 && errno == EAGAIN;
  errors += check_case("enomem_untouched", ok);

  /* Valid alignment succeeds and returns suitably aligned memory. */

  ptr = NULL;
  errno = 0;
  ret = posix_memalign(&ptr, 64, 128);
  ok = ret == 0 && ptr != NULL && ((uintptr_t)ptr & 63) == 0 && errno == 0;
  if (ptr != NULL)
    {
      free(ptr);
    }

  errors += check_case("valid_align64", ok);

  ASSERT(errors == 0);
  return OK;
}
