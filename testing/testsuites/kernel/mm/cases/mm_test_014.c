/****************************************************************************
 * apps/testing/testsuites/kernel/mm/cases/mm_test_014.c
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

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <stdio.h>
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

MEMPOOL_DEFINE(g_static_pool, TEST_BLOCKSIZE, 4, 0, 0);
MEMPOOL_DEFINE(g_max_pool, TEST_BLOCKSIZE, 1, 1, 0);

/* MEMPOOL_DEFINE() always adds MEMPOOL_HEADER_SIZE to expandsize, so it
 * cannot describe a waitable pool: mempool_init() only creates waitsem
 * when expandsize is exactly zero.
 */

aligned_data(MM_ALIGN) static char
  g_wait_buffer[MEMPOOL_REALBLOCKSIZE(TEST_BLOCKSIZE) * 2 +
                MEMPOOL_HEADER_SIZE];

static struct mempool_s g_wait_pool =
{
  .initialbase = g_wait_buffer,
  .initialsize = sizeof(g_wait_buffer),
  .blocksize   = TEST_BLOCKSIZE,
  .expandsize  = 0,
  .maxalloc    = 0,
  .throttle    = 0,
  .wait        = true,
  .name        = "mmtest_wait"
};

MEMPOOL_DEFINE_WITH_THROTTLE_ALIGN(g_throttle_pool, NULL,
                                   TEST_BLOCKSIZE, 4, 0, 0, 1, MM_ALIGN);

static struct mempool_s g_dyn_pool =
{
  .initialbase = NULL,
  .initialsize = MEMPOOL_REALBLOCKSIZE(TEST_BLOCKSIZE) * 4 +
                 MEMPOOL_HEADER_SIZE,
  .blocksize   = TEST_BLOCKSIZE,
  .expandsize  = 0,
  .maxalloc    = 0,
  .throttle    = 0,
  .wait        = true,
  .name        = "mmtest_dyn"
};

static struct mempool_s g_expand_pool =
{
  .initialbase = NULL,
  .initialsize = 0,
  .blocksize   = TEST_BLOCKSIZE,
  .expandsize  = MEMPOOL_REALBLOCKSIZE(TEST_BLOCKSIZE) * 2 +
                 MEMPOOL_HEADER_SIZE,
  .maxalloc    = 0,
  .throttle    = 0,
  .wait        = false,
  .name        = "mmtest_expand"
};

static volatile int g_waiter_ready;
static FAR void *g_waiter_block;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void count_callback(FAR void *blk, FAR void *arg)
{
  (void)blk;
  (*(FAR int *)arg)++;
}

static FAR void *waiter_thread(FAR void *arg)
{
  FAR struct mempool_s *pool = arg;

  g_waiter_ready = 1;
  g_waiter_block = mempool_allocate(pool, UINT_MAX);
  return g_waiter_block;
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

static void test_static_pool(void)
{
  FAR struct mempool_s *pool = &g_static_pool;
  FAR void *blk[4];
  FAR int count;
  struct mempoolinfo_s info;
  struct mallinfo_task minfo;
  struct malltask task;
  struct mm_memdump_s dump;
  int i;

  assert_int_equal(mempool_init(pool), 0);
  assert_int_equal(mempool_navail_throttled(pool, false), 4);

  for (i = 0; i < 4; i++)
    {
      blk[i] = mempool_allocate(pool, 0);
      assert_non_null(blk[i]);
    }

  assert_null(mempool_tryallocate(pool));
  assert_int_equal(mempool_navail_throttled(pool, false), 0);
  assert_true(mempool_member(pool, blk[0]));
  assert_false(mempool_member(pool, &count));

  assert_int_equal(mempool_info(pool, &info), 0);
  assert_int_equal(info.aordblks, 4);
  assert_int_equal(info.ordblks, 0);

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

  count = 0;
  mempool_foreach_used(pool, count_callback, &count);
  assert_int_equal(count, 4);

  count = 0;
  mempool_foreach_free(pool, count_callback, &count);
  assert_int_equal(count, 0);

  init_malltask(&dump, PID_MM_ALLOC);
  mempool_memdump(pool, &dump);
  init_malltask(&dump, PID_MM_FREE);
  mempool_memdump(pool, &dump);
#ifdef CONFIG_MM_RECORD_PID
  init_malltask(&dump, gettid());
  mempool_memdump(pool, &dump);
#endif

  for (i = 0; i < 4; i++)
    {
      mempool_release(pool, blk[i]);
    }

  count = 0;
  mempool_foreach_free(pool, count_callback, &count);
  assert_int_equal(count, 4);

  assert_int_equal(mempool_deinit(pool), 0);
}

static void test_dynamic_pool(void)
{
  FAR struct mempool_s *pool = &g_dyn_pool;
  FAR void *blk[4];
  struct mempoolinfo_s info;
  int i;

  assert_int_equal(mempool_init(pool), 0);
  assert_int_equal(mempool_navail_throttled(pool, false), 4);

  for (i = 0; i < 4; i++)
    {
      blk[i] = mempool_allocate(pool, 0);
      assert_non_null(blk[i]);
    }

  /* mempool_member() covers the static initial region and heap expansion
   * chunks, but not the internally allocated initial region of a dynamic
   * pool, so it is only asserted for the static and expandable pools.
   */

  assert_null(mempool_allocate(pool, 1));
  assert_int_equal(mempool_info(pool, &info), 0);
  assert_int_equal(info.aordblks, 4);

  for (i = 0; i < 4; i++)
    {
      mempool_release(pool, blk[i]);
    }

  assert_int_equal(mempool_deinit(pool), 0);
}

static void test_expand_pool(void)
{
  FAR struct mempool_s *pool = &g_expand_pool;
  FAR void *blk[6];
  int i;

  assert_int_equal(mempool_init(pool), 0);
  assert_null(pool->initialbase);

  for (i = 0; i < 4; i++)
    {
      blk[i] = mempool_allocate(pool, 0);
      assert_non_null(blk[i]);
      assert_true(mempool_member(pool, blk[i]));
    }

  for (i = 0; i < 4; i++)
    {
      mempool_release(pool, blk[i]);
    }

  assert_int_equal(mempool_deinit(pool), 0);
}

static void test_maxalloc_pool(void)
{
  FAR struct mempool_s *pool = &g_max_pool;
  FAR void *blk;

  assert_int_equal(mempool_init(pool), 0);
  blk = mempool_allocate(pool, 0);
  assert_non_null(blk);
  assert_null(mempool_allocate(pool, 0));
  mempool_release(pool, blk);
  assert_int_equal(mempool_deinit(pool), 0);
}

static void test_throttle_pool(void)
{
  FAR struct mempool_s *pool = &g_throttle_pool;
  FAR void *blk[3];
  int i;

  assert_int_equal(mempool_init(pool), 0);

  for (i = 0; i < 3; i++)
    {
      blk[i] = mempool_tryallocate(pool);
      assert_non_null(blk[i]);
    }

  assert_null(mempool_tryallocate(pool));
  assert_int_equal(mempool_navail_throttled(pool, true), 0);
  assert_int_equal(mempool_navail_throttled(pool, false), 1);
  assert_null(mempool_allocate(pool, 0));

  for (i = 0; i < 3; i++)
    {
      mempool_release(pool, blk[i]);
    }

  assert_int_equal(mempool_deinit(pool), 0);
}

static void test_wait_pool(void)
{
  FAR struct mempool_s *pool = &g_wait_pool;
  FAR void *blk[2];
  FAR void *ret = NULL;
  struct mempoolinfo_s info;
  pthread_attr_t attr;
  pthread_t thread;
  int spin;

  assert_int_equal(mempool_init(pool), 0);
  blk[0] = mempool_allocate(pool, 0);
  blk[1] = mempool_allocate(pool, 0);
  assert_non_null(blk[0]);
  assert_non_null(blk[1]);

  g_waiter_ready = 0;
  g_waiter_block = NULL;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8192);
  assert_int_equal(pthread_create(&thread, &attr, waiter_thread, pool), 0);

  for (spin = 0; spin < 1000 && g_waiter_ready == 0; spin++)
    {
      usleep(1000);
    }

  assert_int_equal(g_waiter_ready, 1);

  for (spin = 0; spin < 1000; spin++)
    {
      assert_int_equal(mempool_info(pool, &info), 0);
      if (info.nwaiter > 0)
        {
          break;
        }

      usleep(1000);
    }

  assert_true(info.nwaiter > 0);

  mempool_release(pool, blk[0]);
  assert_int_equal(pthread_join(thread, &ret), 0);
  assert_non_null(ret);

  /* The pool is still empty here: blk[1] and the block handed to the
   * waiter are held, so a 1 ms allocation has to time out.
   */

  assert_null(mempool_allocate(pool, 1));

  mempool_release(pool, blk[1]);
  mempool_release(pool, ret);

  assert_int_equal(mempool_deinit(pool), 0);
}

static void test_procfs(void)
{
#if defined(CONFIG_FS_PROCFS) && !defined(CONFIG_FS_PROCFS_EXCLUDE_MEMPOOL)
  char buf[128];
  ssize_t n;
  int fd;

  fd = open("/proc/mempool", O_RDONLY);
  if (fd < 0)
    {
      printf("WARN: /proc/mempool not available\n");
      return;
    }

  n = read(fd, buf, sizeof(buf));
  assert_true(n >= 0);
  close(fd);

  fd = open("/proc/mempool", O_WRONLY);
  if (fd < 0)
    {
      printf("WARN: /proc/mempool is not writable\n");
      return;
    }

  /* Keep one test pool registered so the named dump path is exercised. */

  assert_int_equal(mempool_init(&g_static_pool), 0);

  n = write(fd, "info", 4);
  assert_int_equal(n, 4);
  n = write(fd, "dump g_static_pool", 18);
  assert_int_equal(n, 18);
#ifdef CONFIG_ARCH_SIM
  n = write(fd, "dump all", 8);
  assert_int_equal(n, 8);
#endif
  close(fd);
  assert_int_equal(mempool_deinit(&g_static_pool), 0);
#endif
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_nuttx_mm14(FAR void **state)
{
  (void)state;

  test_static_pool();
  test_dynamic_pool();
  test_expand_pool();
  test_maxalloc_pool();
  test_throttle_pool();
  test_wait_pool();
  test_procfs();
}
