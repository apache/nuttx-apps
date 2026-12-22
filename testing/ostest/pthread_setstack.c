/****************************************************************************
 * apps/testing/ostest/pthread_setstack.c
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
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* With CONFIG_TLS_ALIGNED, the stack must be aligned to its maximum size.
 * Otherwise, 64 bytes is more than any architecture needs.
 */

#ifdef CONFIG_TLS_ALIGNED
#  define SETSTACK_ALIGN (1 << CONFIG_TLS_LOG2_MAXSTACK)
#  define SETSTACK_SIZE  SETSTACK_ALIGN
#else
#  define SETSTACK_ALIGN 64
#  define SETSTACK_SIZE  STACKSIZE
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR void *setstack_thread(FAR void *arg)
{
  /* errno is in the TLS at the start of the stack */

  errno = EAGAIN;
  return errno == EAGAIN ? arg : NULL;
}

static int setstack_create(FAR void *stack, FAR void **result)
{
  pthread_attr_t attr;
  pthread_t thread;
  int ret;

  pthread_attr_init(&attr);
  ret = pthread_attr_setstack(&attr, stack, SETSTACK_SIZE);
  if (ret == 0)
    {
      ret = pthread_create(&thread, &attr, setstack_thread, stack);
    }

  pthread_attr_destroy(&attr);
  if (ret == 0)
    {
      ret = pthread_join(thread, result);
    }

  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void pthread_setstack_test(void)
{
  FAR void *result = NULL;
  FAR void *mem;
  FAR char *stack;
  int ret;

  ret = posix_memalign(&mem, SETSTACK_ALIGN, SETSTACK_SIZE + SETSTACK_ALIGN);
  if (ret != 0)
    {
      printf("pthread_setstack_test: ERROR: posix_memalign failed: %d\n",
             ret);
      ASSERT(false);
      return;
    }

  stack = mem;

  /* An aligned stack of the caller works */

  ret = setstack_create(stack, &result);
  if (ret != 0 || result != stack)
    {
      printf("pthread_setstack_test: ERROR: aligned stack: %d\n", ret);
      ASSERT(false);
    }

  /* An odd address is not aligned on any architecture: EINVAL */

  ret = setstack_create(stack + 1, &result);
  if (ret != EINVAL)
    {
      printf("pthread_setstack_test: ERROR: stack not aligned: %d\n", ret);
      ASSERT(false);
    }
  else
    {
      printf("pthread_setstack_test: stack not aligned: EINVAL\n");
    }

  free(mem);
}
