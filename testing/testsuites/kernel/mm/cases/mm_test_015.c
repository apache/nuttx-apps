/****************************************************************************
 * apps/testing/testsuites/kernel/mm/cases/mm_test_015.c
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
#include <nuttx/compiler.h>

#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>

#include <nuttx/mm/mempool.h>
#include <nuttx/mm/mm.h>

#include "MmTest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_BLOCKSIZE 64

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* Keep prealloc and dynalloc equal so mempool_deinit()'s initial block count
 * matches the size of the expansion chunk.
 */

MEMPOOL_DEFINE(g_iter_pool, TEST_BLOCKSIZE, 2, 0, 2);

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void count_callback(FAR void *blk, FAR void *arg)
{
  (void)blk;
  (*(FAR int *)arg)++;
}

static void init_malltask(FAR struct malltask *task, pid_t pid)
{
  memset(task, 0, sizeof(*task));
  task->pid = pid;
#ifdef CONFIG_MM_RECORD_SEQNO
  task->seqmin = 0;
  task->seqmax = ULONG_MAX;
#endif
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_nuttx_mm15(FAR void **state)
{
  FAR struct mempool_s *pool = &g_iter_pool;
  FAR void *blk[4];
  FAR int count;
  struct mallinfo_task minfo;
  struct malltask task;
  struct mm_memdump_s dump;
  int i;

  (void)state;

  assert_int_equal(mempool_init(pool), 0);

  /* Two blocks come from the initial region, two from one expansion. */

  for (i = 0; i < 4; i++)
    {
      blk[i] = mempool_allocate(pool, 0);
      assert_non_null(blk[i]);
      assert_true(mempool_member(pool, blk[i]));
    }

  count = 0;
  mempool_foreach_used(pool, count_callback, &count);
  assert_int_equal(count, 4);

  count = 0;
  mempool_foreach_free(pool, count_callback, &count);
  assert_int_equal(count, 0);

  init_malltask(&task, PID_MM_ALLOC);
  minfo = mempool_info_task(pool, &task);
  assert_int_equal(minfo.aordblks, 4);

  init_malltask(&task, PID_MM_FREE);
  minfo = mempool_info_task(pool, &task);
  assert_int_equal(minfo.aordblks, 0);

#ifdef CONFIG_MM_RECORD_PID
  init_malltask(&task, gettid());
  minfo = mempool_info_task(pool, &task);
  assert_int_equal(minfo.aordblks, 4);
#endif

  init_malltask(&dump, PID_MM_ALLOC);
  mempool_memdump(pool, &dump);
  init_malltask(&dump, PID_MM_FREE);
  mempool_memdump(pool, &dump);
#ifdef CONFIG_MM_RECORD_PID
  init_malltask(&dump, gettid());
  mempool_memdump(pool, &dump);
#endif

  /* Turning backtrace recording off exercises the record stack-NULL path
   * and the dump callback without a formatted backtrace.
   */

#if defined(CONFIG_FS_PROCFS) && !defined(CONFIG_FS_PROCFS_EXCLUDE_MEMPOOL) \
    && defined(CONFIG_MM_RECORD_STACK)
  pool->procfs.backtrace = false;
#endif

  mempool_release(pool, blk[2]);
  blk[2] = mempool_allocate(pool, 0);
  assert_non_null(blk[2]);
  init_malltask(&dump, PID_MM_ALLOC);
  mempool_memdump(pool, &dump);

  mempool_release(pool, blk[2]);
  mempool_release(pool, blk[3]);

  count = 0;
  mempool_foreach_used(pool, count_callback, &count);
  assert_int_equal(count, 2);

  count = 0;
  mempool_foreach_free(pool, count_callback, &count);
  assert_int_equal(count, 2);

  mempool_release(pool, blk[0]);
  mempool_release(pool, blk[1]);

  count = 0;
  mempool_foreach_used(pool, count_callback, &count);
  assert_int_equal(count, 0);

  count = 0;
  mempool_foreach_free(pool, count_callback, &count);
  assert_int_equal(count, 4);

  assert_int_equal(mempool_deinit(pool), 0);
}
