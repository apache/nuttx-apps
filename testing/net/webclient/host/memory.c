/****************************************************************************
 * apps/testing/net/webclient/host/memory.c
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

/* How much memory does a request need?  The numbers of this host are not the
 * ones of a microcontroller, but if one of them grows, the other does too.
 * So this fails if the heap or the stack is above a limit.  To raise a limit
 * has to be a decision.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fake.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define STACK_COLOR 0xa5

/* Bytes, on a host with 64 bits and with -Os */

#define STACK_LIMIT 720u

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct limit_s
{
  size_t heap;                 /* The sum of all blocks at one time */
  unsigned int nblocks;        /* The number of allocations */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* In the order of g_fake_cases */

static const struct limit_s g_limits[] =
{
  {
    480, 2
  },
  {
    480, 2
  },
  {
    520, 2
  },
  {
    560, 3
  },
  {
    580, 3
  },
  {
    660, 4
  }
};

static unsigned char g_stack[256 * 1024] aligned_data(16384);
static struct webclient_context g_ctx;
static int g_result;
static size_t g_top;
static size_t g_used;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: sink
 ****************************************************************************/

static int sink(FAR char **buffer, int offset, int datend, FAR int *buflen,
                FAR void *arg)
{
  return 0;
}

/****************************************************************************
 * Name: request
 *
 * Description:
 *   Do the request of a case.
 *
 ****************************************************************************/

static noinline_function void request(FAR const struct fake_case_s *c)
{
  fake_case(c, &g_ctx);
  g_ctx.sink_callback = sink;
  g_result            = webclient_perform(&g_ctx);
}

/****************************************************************************
 * Name: stack_used
 *
 * Description:
 *   How much of the stack is not as run() left it?
 *
 ****************************************************************************/

static size_t stack_used(void)
{
  size_t n = 0;

  while (g_stack[n] == STACK_COLOR)
    {
      n++;
    }

  return g_top - n;
}

/****************************************************************************
 * Name: run
 ****************************************************************************/

static FAR void *run(FAR void *arg)
{
  volatile unsigned char here;

  /* Color the stack below this function.  The distance is for the frame of
   * memset() and for what the ABI lets a function use below its frame.
   */

  g_top = (uintptr_t)&here - (uintptr_t)g_stack;
  memset(g_stack, STACK_COLOR, g_top - 256);
  request(arg);
  g_used = stack_used();
  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  pthread_attr_t attr;
  pthread_t thread;
  int failed = 0;
  int i;

  FAKE_CHECK(g_fake_ncases == sizeof(g_limits) / sizeof(g_limits[0]));
  pthread_attr_init(&attr);
  FAKE_CHECK(pthread_attr_setstack(&attr, g_stack, sizeof(g_stack)) == 0);

  printf("%-32s %14s %14s %14s\n", "", "heap (limit)", "blocks",
         "stack (limit)");
  for (i = 0; i < g_fake_ncases; i++)
    {
      FAR const struct fake_case_s *c = &g_fake_cases[i];
      FAR const struct limit_s *limit = &g_limits[i];
      bool ok;

      /* The first time also needs stack to bind the functions of the C
       * library, so only the second one counts.
       */

      request(c);
      FAKE_CHECK(pthread_create(&thread, &attr, run, (FAR void *)c) == 0);
      pthread_join(thread, NULL);
      fake_check_end();
      FAKE_CHECK(g_result == 0 && g_ctx.http_status == 200);

      ok = g_fake.peak <= limit->heap &&
           g_fake.nblocks <= limit->nblocks && g_used <= STACK_LIMIT;
      printf("%-32s %6zu (%5zu) %6u (%5u) %6zu (%5u)%s\n", c->name,
             g_fake.peak, limit->heap, g_fake.nblocks, limit->nblocks,
             g_used, STACK_LIMIT, ok ? "" : "  TOO MUCH");
      failed += !ok;
    }

  pthread_attr_destroy(&attr);
  return failed == 0 ? 0 : 1;
}
