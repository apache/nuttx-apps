/****************************************************************************
 * apps/testing/testsuites/kernel/mm/cases/mm_test_016.c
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
#include <nuttx/nuttx.h>

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include <cmocka.h>

#include <nuttx/mm/mempool.h>
#include <nuttx/mm/mm.h>

#include "MmTest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ALLOC_MAGIC 0x5a5a1234
#define ALLOC_MAX   64

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct alloc_hdr_s
{
  FAR void *base;
  size_t    size;
  size_t    magic;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static FAR void *g_allocs[ALLOC_MAX];
static int g_nallocs;
static int g_fail_count;
static int g_fail_always;
static uint8_t g_fake[64];

static const size_t g_poolsize_a[] =
{
  64, 128, 192
};

static const size_t g_poolcount_a[] =
{
  2, 2, 2
};

static const size_t g_poolsize_b[] =
{
  256, 384, 512
};

static const size_t g_poolsize_c[] =
{
  256, 384, 640
};

static const struct mm_pool_config_s g_cfg_a =
{
  .poolsize       = g_poolsize_a,
  .poolcount      = g_poolcount_a,
  .npools         = 3,
  .throttle       = 0,
  .threshold      = 0,
  .chunksize      = 0,
  .init_chunksize = 0,
  .expandsize     = 256,
  .dict_expandsize = 0
};

static const struct mm_pool_config_s g_cfg_a_throttle =
{
  .poolsize       = g_poolsize_a,
  .poolcount      = g_poolcount_a,
  .npools         = 3,
  .throttle       = 1,
  .threshold      = 0,
  .chunksize      = 0,
  .init_chunksize = 0,
  .expandsize     = 256,
  .dict_expandsize = 0
};

static const struct mm_pool_config_s g_cfg_b =
{
  .poolsize       = g_poolsize_b,
  .poolcount      = NULL,
  .npools         = 3,
  .throttle       = 0,
  .threshold      = 0,
  .chunksize      = 0,
  .init_chunksize = 0,
  .expandsize     = 4096,
  .dict_expandsize = 4096
};

static const struct mm_pool_config_s g_cfg_c =
{
  .poolsize       = g_poolsize_c,
  .poolcount      = NULL,
  .npools         = 3,
  .throttle       = 0,
  .threshold      = 0,
  .chunksize      = 0,
  .init_chunksize = 0,
  .expandsize     = 4096,
  .dict_expandsize = 4096
};

static const struct mm_pool_config_s g_cfg_d =
{
  .poolsize       = g_poolsize_b,
  .poolcount      = NULL,
  .npools         = 3,
  .throttle       = 0,
  .threshold      = 0,
  .chunksize      = 8192,
  .init_chunksize = 4096,
  .expandsize     = 4096,
  .dict_expandsize = 4096
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void track_add(FAR void *ptr)
{
  if (g_nallocs < ALLOC_MAX)
    {
      g_allocs[g_nallocs++] = ptr;
    }
}

static void track_del(FAR void *ptr)
{
  int i;

  for (i = 0; i < g_nallocs; i++)
    {
      if (g_allocs[i] == ptr)
        {
          g_allocs[i] = g_allocs[--g_nallocs];
          return;
        }
    }
}

static FAR void *mpool_test_alloc(FAR void *arg, size_t alignment,
                                  size_t size)
{
  FAR char *base;
  FAR char *ptr;
  FAR struct alloc_hdr_s *hdr;

  (void)arg;

  if (g_fail_always || (g_fail_count > 0 && --g_fail_count == 0))
    {
      return NULL;
    }

  base = memalign(alignment, size + alignment + sizeof(*hdr));
  if (base == NULL)
    {
      return NULL;
    }

  ptr = (FAR char *)ALIGN_UP((uintptr_t)base + sizeof(*hdr), alignment);
  hdr = (FAR struct alloc_hdr_s *)(ptr - sizeof(*hdr));
  hdr->base = base;
  hdr->size = size;
  hdr->magic = ALLOC_MAGIC;

  track_add(ptr);
  return ptr;
}

static void mpool_test_free(FAR void *arg, FAR void *addr)
{
  FAR struct alloc_hdr_s *hdr;

  (void)arg;

  if (addr == NULL)
    {
      return;
    }

  hdr = (FAR struct alloc_hdr_s *)((FAR char *)addr - sizeof(*hdr));
  if (hdr->magic != ALLOC_MAGIC)
    {
      return;
    }

  hdr->magic = 0;
  track_del(addr);
  free(hdr->base);
}

static size_t mpool_test_alloc_size(FAR void *arg, FAR void *addr)
{
  FAR struct alloc_hdr_s *hdr;

  (void)arg;

  if (addr == NULL)
    {
      return 0;
    }

  hdr = (FAR struct alloc_hdr_s *)((FAR char *)addr - sizeof(*hdr));
  return hdr->magic == ALLOC_MAGIC ? hdr->size : 0;
}

static void free_all_tracked(void)
{
  while (g_nallocs > 0)
    {
      mpool_test_free(NULL, g_allocs[g_nallocs - 1]);
    }
}

static void count_pool_callback(FAR struct mempool_s *pool, FAR void *arg)
{
  FAR int *count = arg;

  (void)pool;
  (*count)++;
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

static FAR struct mempool_multiple_s *
make_multiple(FAR const char *name, FAR const struct mm_pool_config_s *cfg)
{
  return mempool_multiple_init(name, cfg, mpool_test_alloc,
                               mpool_test_alloc_size,
                               mpool_test_free, NULL);
}

static void exercise_common(FAR struct mempool_multiple_s *mpool,
                            size_t allocsize)
{
  FAR struct mempool_s *pool;
  FAR void *blk;
  FAR void *blk2;
  struct mallinfo_task minfo;
  struct malltask task;
  struct mm_memdump_s dump;
  int count = 0;

  blk = mempool_multiple_alloc(mpool, allocsize);
  assert_non_null(blk);
  assert_true(mempool_multiple_member(mpool, blk));
  assert_true(mempool_multiple_alloc_size(mpool, blk) > 0);

  blk2 = mempool_multiple_realloc(mpool, blk, allocsize + 16);
  assert_non_null(blk2);
  assert_int_equal(mempool_multiple_free(mpool, blk2), 0);

  mempool_multiple_foreach(mpool, count_pool_callback, &count);
  assert_int_equal(count, 3);

  init_malltask(&task, PID_MM_ALLOC);
  minfo = mempool_multiple_info_task(mpool, &task);
  (void)minfo;

  init_malltask(&task, PID_MM_FREE);
  minfo = mempool_multiple_info_task(mpool, &task);
  (void)minfo;

  init_malltask(&dump, PID_MM_ALLOC);
  mempool_multiple_memdump(mpool, &dump);

  pool = mpool->pools;
  assert_non_null(pool);
}

static void test_poolcount_mode(void)
{
  FAR struct mempool_multiple_s *mpool;
  FAR void *blk[3];
  FAR void *big;
  int i;

  g_fail_count = 0;
  g_fail_always = 0;
  mpool = make_multiple("mmtest_mp_a", &g_cfg_a);
  assert_non_null(mpool);

  for (i = 0; i < 3; i++)
    {
      blk[i] = mempool_multiple_alloc(mpool, 32 + (size_t)i * 64);
      assert_non_null(blk[i]);
      assert_true(mempool_multiple_member(mpool, blk[i]));
    }

  big = mempool_multiple_memalign(mpool, 8, 32);
  assert_non_null(big);
  assert_true(mempool_multiple_member(mpool, big));
  assert_int_equal(mempool_multiple_free(mpool, big), 0);

  exercise_common(mpool, 64);
  (void)mempool_multiple_mallinfo(mpool);

  /* A pointer that does not come from the pool is rejected. */

  assert_int_equal(mempool_multiple_free(mpool, g_fake + 32), -EINVAL);

  for (i = 0; i < 3; i++)
    {
      assert_int_equal(mempool_multiple_free(mpool, blk[i]), 0);
    }

  mempool_multiple_deinit(mpool);
  free_all_tracked();
}

static void test_throttle_fallback(void)
{
  FAR struct mempool_multiple_s *mpool;
  FAR void *blk[3];
  int i;

  g_fail_count = 0;
  g_fail_always = 0;
  mpool = make_multiple("mmtest_mp_t", &g_cfg_a_throttle);
  assert_non_null(mpool);

  /* Pool 0 rejects when one block remains, so the request falls through to
   * pool 1 and then pool 2.  The fourth request has no larger pool left.
   */

  blk[0] = mempool_multiple_alloc(mpool, 32);
  assert_non_null(blk[0]);

  blk[1] = mempool_multiple_alloc(mpool, 64);
  assert_non_null(blk[1]);

  blk[2] = mempool_multiple_alloc(mpool, 100);
  assert_non_null(blk[2]);

  assert_null(mempool_multiple_alloc(mpool, 120));

  for (i = 0; i < 3; i++)
    {
      assert_int_equal(mempool_multiple_free(mpool, blk[i]), 0);
    }

  mempool_multiple_deinit(mpool);
  free_all_tracked();
}

static void test_dict_mode(void)
{
  FAR struct mempool_multiple_s *mpool;
  FAR void *blk[3];
  int i;

  g_fail_count = 0;
  g_fail_always = 0;
  mpool = make_multiple("mmtest_mp_b", &g_cfg_b);
  assert_non_null(mpool);

  for (i = 0; i < 3; i++)
    {
      blk[i] = mempool_multiple_alloc(mpool, 256 + (size_t)i * 64);
      assert_non_null(blk[i]);
      assert_true(mempool_multiple_member(mpool, blk[i]));
      assert_true(mempool_multiple_alloc_size(mpool, blk[i]) >= 256);
    }

  exercise_common(mpool, 256);
  (void)mempool_multiple_mallinfo(mpool);

  for (i = 0; i < 3; i++)
    {
      assert_int_equal(mempool_multiple_free(mpool, blk[i]), 0);
    }

  mempool_multiple_deinit(mpool);
  free_all_tracked();
}

static void test_binary_search_mode(void)
{
  FAR struct mempool_multiple_s *mpool;
  FAR void *blk[3];
  int i;

  g_fail_count = 0;
  g_fail_always = 0;
  mpool = make_multiple("mmtest_mp_c", &g_cfg_c);
  assert_non_null(mpool);

  blk[0] = mempool_multiple_alloc(mpool, 256);
  blk[1] = mempool_multiple_alloc(mpool, 300);
  blk[2] = mempool_multiple_alloc(mpool, 640);
  assert_non_null(blk[0]);
  assert_non_null(blk[1]);
  assert_non_null(blk[2]);

  assert_null(mempool_multiple_alloc(mpool, 700));

  for (i = 0; i < 3; i++)
    {
      assert_int_equal(mempool_multiple_free(mpool, blk[i]), 0);
    }

  mempool_multiple_deinit(mpool);
  free_all_tracked();
}

static void test_chunk_mode(void)
{
  FAR struct mempool_multiple_s *mpool;
  FAR void *blk[2];
  int i;

  g_fail_count = 0;
  g_fail_always = 0;
  mpool = make_multiple("mmtest_mp_d", &g_cfg_d);
  assert_non_null(mpool);

  blk[0] = mempool_multiple_alloc(mpool, 256);
  blk[1] = mempool_multiple_alloc(mpool, 384);
  assert_non_null(blk[0]);
  assert_non_null(blk[1]);

  (void)mempool_multiple_mallinfo(mpool);

  for (i = 0; i < 2; i++)
    {
      assert_int_equal(mempool_multiple_free(mpool, blk[i]), 0);
    }

  mempool_multiple_deinit(mpool);
  free_all_tracked();
}

static void test_failure_paths(void)
{
  struct mm_pool_config_s bad;
  FAR struct mempool_multiple_s *mpool;

  /* Fail the mpool allocation itself. */

  g_fail_count = 1;
  assert_null(make_multiple("mmtest_mp_f0", &g_cfg_a));
  assert_int_equal(g_nallocs, 0);

  /* Fail the first per-pool initial allocation. */

  g_fail_count = 2;
  assert_null(make_multiple("mmtest_mp_f1", &g_cfg_a));
  free_all_tracked();
  assert_int_equal(g_nallocs, 0);

  /* Fail the dictionary allocation in dict mode. */

  g_fail_count = 2;
  assert_null(make_multiple("mmtest_mp_f2", &g_cfg_b));
  free_all_tracked();
  assert_int_equal(g_nallocs, 0);

  /* Fail every pool expansion: the allocation returns NULL. */

  g_fail_count = 0;
  g_fail_always = 0;
  mpool = make_multiple("mmtest_mp_f3", &g_cfg_b);
  assert_non_null(mpool);
  g_fail_always = 1;
  assert_null(mempool_multiple_alloc(mpool, 256));
  g_fail_always = 0;
  mempool_multiple_deinit(mpool);
  free_all_tracked();

  /* A non power-of-two expandsize is rejected. */

  bad = g_cfg_b;
  bad.expandsize = 3000;
  assert_null(make_multiple("mmtest_mp_f4", &bad));
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_nuttx_mm16(FAR void **state)
{
  (void)state;

  test_poolcount_mode();
  test_throttle_fallback();
  test_dict_mode();
  test_binary_search_mode();
  test_chunk_mode();
  test_failure_paths();
}
