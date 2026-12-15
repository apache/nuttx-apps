/****************************************************************************
 * apps/testing/kfence/kfence_main.c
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
#include <limits.h>
#include <malloc.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/compiler.h>
#include <nuttx/mm/kfence.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define INJECT_MAX 1000
#define CHURN_MAX  40
#define CACHE_SIZE 8
#define GROW_SIZE  20
#define OOM_BLOCKS 32
#define OOM_SIZE   16384
#define OOM_RETRY  (384 * 1024)
#define EVICT_SIZE 32

#ifndef CONFIG_DISABLE_PTHREAD
#  define CONC_TASKS   6
#  define CONC_ITERS   3000
#  define CONC_RING    16
#  define CONC_SHARED  64
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
#  define GDEMO_SITES  129
#  define GDEMO_BLOCKS (3 * GDEMO_SITES)
#  define SDEMO_BACKLOG 30
#  define SDEMO_WARMUP  16
#  define BENCH_SITES    128
#  define BENCH_PER_SITE 6
#  define BENCH_SCANS    5
#  define BENCH_PAIRS    20

/* Expand separate malloc calls.  A loop would create just one site.
 * Each expansion has a distinct request size and destination.
 */

#  define GDEMO_SITE(n) \
  do \
    { \
      if ((n) >= first && (n) < last) \
        { \
          blocks[n] = malloc(base + (n)); \
        } \
    } \
  while (0)

#  define GDEMO_EIGHT(n) \
  do \
    { \
      GDEMO_SITE((n) + 0); \
      GDEMO_SITE((n) + 1); \
      GDEMO_SITE((n) + 2); \
      GDEMO_SITE((n) + 3); \
      GDEMO_SITE((n) + 4); \
      GDEMO_SITE((n) + 5); \
      GDEMO_SITE((n) + 6); \
      GDEMO_SITE((n) + 7); \
    } \
  while (0)
#endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum result_e
{
  TEST_PASS,
  TEST_FAIL,
  TEST_SKIP
};

enum fault_e
{
  OVERFLOW,
  UAF,
  DOUBLE_FREE,
  NFAULTS
};

struct suite_s
{
  int total;
  int passed;
  int skipped;
};

#ifndef CONFIG_DISABLE_PTHREAD
struct conc_block_s
{
  FAR void *data;
  size_t size;
  unsigned char pattern;
  int owner;
};

struct conc_worker_s
{
  FAR struct conc_run_s *run;
  struct conc_block_s ring[CONC_RING];
  int id;
  unsigned int seed;
  unsigned int errors;
  unsigned int fails;
  unsigned int ops;
  unsigned int handoffs;
  bool finished;
};

struct conc_run_s
{
  pthread_rwlock_t gate;
  pthread_mutex_t lock;
  bool ready;
  struct conc_block_s shared[CONC_SHARED];
  struct conc_worker_s workers[CONC_TASKS];
};
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static bool parse_number(FAR const char *arg, int min, int max,
                         FAR int *out)
{
  FAR char *end;
  long value;

  errno = 0;
  value = strtol(arg, &end, 10);
  if (errno || end == arg || *end != '\0' || value < min || value > max)
    {
      return false;
    }

  *out = (int)value;
  return true;
}

static void reports(FAR unsigned int *counts)
{
  mm_kfence_counters(NULL, &counts[OVERFLOW], &counts[UAF],
                     &counts[DOUBLE_FREE]);
}

static unsigned int report_total(void)
{
  unsigned int counts[NFAULTS];

  reports(counts);
  return counts[OVERFLOW] + counts[UAF] + counts[DOUBLE_FREE];
}

/* Separate the deliberate test operations from the allocator calls.
 * Only run these tests on a quiet debug system with quarantine enabled.
 */

static noinline_function void test_release(FAR void *p)
{
  free(p);
}

static noinline_function void test_write(FAR volatile unsigned char *p,
                                         size_t offset)
{
  p[offset] = 0x3c;
}

static bool churn(size_t size, int count)
{
  FAR void *blocks[CHURN_MAX];
  int i;
  int j;

  for (i = 0; i < count; i++)
    {
      blocks[i] = malloc(size);
      if (blocks[i] == NULL)
        {
          break;
        }

      memset(blocks[i], 0x42, size);
    }

  for (j = 0; j < i; j++)
    {
      free(blocks[j]);
    }

  return i == count;
}

/* Never inject into a sampled-out or dropped allocation. Only the target
 * contributes to the tracked count, not the additional churn allocations.
 */

static bool inject_one(enum fault_e fault, FAR unsigned int *tracked)
{
  static const size_t sizes[NFAULTS] =
  {
    32, 48, 24
  };

  FAR unsigned char *p;
  bool active;

  p = malloc(sizes[fault]);
  if (p == NULL)
    {
      return false;
    }

  memset(p, 0x5a, sizes[fault]);
  active = mm_kfence_is_tracked(p);
  if (active)
    {
      (*tracked)++;
      if (fault == OVERFLOW)
        {
          test_write(p, sizes[fault]);
        }
    }

  test_release(p);
  if (fault == UAF)
    {
      if (active)
        {
          test_write(p, 10);
        }

      return churn(48, CHURN_MAX);
    }

  if (active && fault == DOUBLE_FREE)
    {
      test_release(p);
    }

  return true;
}

static int kfence_inject(int count)
{
  static FAR const char * const names[] =
  {
    "overflow", "uaf", "doublefree"
  };

  unsigned int before[NFAULTS];
  unsigned int after[NFAULTS];
  unsigned int tracked;
  unsigned int hits;
  unsigned int rate;
  int result = EXIT_SUCCESS;
  int fault;
  int i;

  for (fault = 0; fault < NFAULTS; fault++)
    {
      tracked = 0;
      reports(before);
      for (i = 0; i < count; i++)
        {
          if (!inject_one(fault, &tracked))
            {
              printf("KFENCE INJECT %s ALLOC FAIL at %d\n", names[fault], i);
              return EXIT_FAILURE;
            }
        }

      reports(after);
      hits = after[fault] - before[fault];
      rate = hits * 1000 / count;
      printf("KFENCE INJECT class=%s n=%d hits=%u rate=%u.%u%% tracked=%u\n",
             names[fault], count, hits, rate / 10, rate % 10, tracked);

      for (i = 0; i < NFAULTS; i++)
        {
          if (after[i] - before[i] != (i == fault ? tracked : 0))
            {
              result = EXIT_FAILURE;
            }
        }

      if (!tracked)
        {
          printf("KFENCE INJECT %s SKIP untracked\n", names[fault]);
          result = EXIT_FAILURE;
        }
    }

  mm_kfence_stats();
  printf("KFENCE INJECT DONE\n");
  return result;
}

static int kfence_cases(void)
{
  unsigned int before = report_total();
  unsigned int seed = 12345;
  FAR void *p;
  size_t size;
  int i;

  if (!churn(32, 1) || report_total() != before ||
      kfence_inject(1) != EXIT_SUCCESS)
    {
      return EXIT_FAILURE;
    }

  before = report_total();
  for (i = 0; i < 1000; i++)
    {
      seed = seed * 1103515245u + 12345u;
      size = 8 + ((seed >> 16) % 249);
      p = malloc(size);
      if (p == NULL)
        {
          return EXIT_FAILURE;
        }

      memset(p, 0x44, size);
      free(p);
    }

  if (report_total() != before)
    {
      return EXIT_FAILURE;
    }

  printf("KFENCE CASES PASS\n");
  return EXIT_SUCCESS;
}

static bool fill_ok(FAR const unsigned char *p, size_t len)
{
  size_t i;

  for (i = 0; i < len; i++)
    {
      if (p[i] != 0x61)
        {
          return false;
        }
    }

  return true;
}

static void record(FAR struct suite_s *suite, FAR const char *name,
                   enum result_e result, unsigned int before,
                   unsigned int expected)
{
  unsigned int delta = report_total() - before;

  if (delta != (result == TEST_SKIP ? 0 : expected))
    {
      result = TEST_FAIL;
    }

  suite->total++;
  suite->passed += result == TEST_PASS;
  suite->skipped += result == TEST_SKIP;
  printf("KFENCE LEGAL %s %s reports_delta=%u\n", name,
         result == TEST_PASS ? "PASS" : result == TEST_SKIP ? "SKIP" :
         "FAIL", delta);
}

/* Exercise a resize, including preservation of tracking, the prefix and
 * the advertised capacity. A guard allocation encourages relocation.
 */

static enum result_e resize_test(size_t from, size_t to, size_t align,
                                 bool move, bool positive)
{
  FAR unsigned char *p;
  FAR unsigned char *q;
  FAR void *guard = NULL;
  uintptr_t oldaddr;
  enum result_e result = TEST_FAIL;

  p = align ? memalign(align, from) : malloc(from);
  if (p == NULL)
    {
      return TEST_FAIL;
    }

  if (!mm_kfence_is_tracked(p))
    {
      free(p);
      return TEST_SKIP;
    }

  if (move)
    {
      guard = malloc(32);
      if (guard == NULL)
        {
          free(p);
          return TEST_FAIL;
        }
    }

  memset(p, 0x61, from);
  if (positive)
    {
      test_write(p, from);
    }

  oldaddr = (uintptr_t)p;
  q = realloc(p, to);
  if (q == NULL)
    {
      free(p);
    }
  else
    {
      if (mm_kfence_is_tracked(q) && malloc_size(q) == to &&
          fill_ok(q, from < to ? from : to))
        {
          memset(q, 0x62, to);
          result = TEST_PASS;
          if (move && oldaddr == (uintptr_t)q)
            {
              result = TEST_SKIP;
            }
          else if (to < from && !churn(48, 8))
            {
              result = TEST_FAIL;
            }
        }

      free(q);
    }

  free(guard);
  return result;
}

static enum result_e steps_test(void)
{
  static const size_t steps[] =
  {
    64, 65, 64, 71, 63, 72, 56, 80
  };

  FAR unsigned char *p;
  FAR unsigned char *q;
  size_t prev = 64;
  size_t i;

  p = malloc(prev);
  if (p == NULL)
    {
      return TEST_FAIL;
    }

  if (!mm_kfence_is_tracked(p))
    {
      free(p);
      return TEST_SKIP;
    }

  memset(p, 0x61, prev);
  for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
    {
      q = realloc(p, steps[i]);
      if (q == NULL)
        {
          free(p);
          return TEST_FAIL;
        }

      p = q;
      if (!mm_kfence_is_tracked(p) || malloc_size(p) != steps[i] ||
          !fill_ok(p, prev < steps[i] ? prev : steps[i]))
        {
          free(p);
          return TEST_FAIL;
        }

      prev = steps[i];
      memset(p, 0x61, prev);
    }

  free(p);
  return TEST_PASS;
}

static enum result_e zero_test(void)
{
  FAR void *p;
  FAR void *q;

  p = realloc(NULL, 48);
  if (p == NULL)
    {
      return TEST_FAIL;
    }

  if (!mm_kfence_is_tracked(p))
    {
      free(p);
      return TEST_SKIP;
    }

  /* The NuttX default allocator returns a minimum-sized block here. */

  q = realloc(p, 0);
  if (q == NULL)
    {
      return TEST_FAIL;
    }

  free(q);
  return TEST_PASS;
}

static enum result_e rollback_test(void)
{
  FAR unsigned char *p;
  FAR void *q;
  unsigned int before;
  unsigned int after;
  size_t held;
  size_t left;
  bool ok;

  p = malloc(64);
  if (p == NULL)
    {
      return TEST_FAIL;
    }

  if (!mm_kfence_is_tracked(p))
    {
      free(p);
      return TEST_SKIP;
    }

  memset(p, 0x61, 64);
  mm_kfence_oom_stats(&before, &held);
  q = realloc(p, (size_t)256 * 1024 * 1024);
  mm_kfence_oom_stats(&after, &left);
  printf("KFENCE probe retry=%s qbytes_before=%zu qbytes_after=%zu "
         "oom_drained_delta=%u\n", q == NULL ? "failed" : "ok",
         held, left, after - before);
  if (q != NULL)
    {
      /* This heap is too large to force the intended failure path. */

      free(q);
      return TEST_SKIP;
    }

  ok = fill_ok(p, 64) && mm_kfence_is_tracked(p) && malloc_size(p) == 64;
  memset(p, 0x62, 64);
  free(p);
  return ok ? TEST_PASS : TEST_FAIL;
}

static enum result_e capacity_test(size_t align)
{
  FAR void *p;
  enum result_e result = TEST_FAIL;

  p = align ? memalign(align, 37) : malloc(37);
  if (p != NULL)
    {
      if (!mm_kfence_is_tracked(p))
        {
          result = TEST_SKIP;
        }
      else if ((!align || (uintptr_t)p % align == 0) &&
               malloc_size(p) == 37)
        {
          memset(p, 0x63, 37);
          result = TEST_PASS;
        }

      free(p);
    }

  return result;
}

static enum result_e odd_test(void)
{
  static const size_t sizes[] =
  {
    1, 7, 15, 17, 31, 33, 63, 127, 128, 129, 255
  };

  enum result_e result;
  size_t i;

  for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
    {
      result = resize_test(sizes[i], sizes[i] + 8, 0, false, false);
      if (result != TEST_PASS)
        {
          return result;
        }
    }

  return TEST_PASS;
}

static int kfence_legal(void)
{
  struct suite_s suite =
  {
    0
  };

  unsigned int before;
  char name[32];
  size_t align;

  before = report_total();
  record(&suite, "realloc-grow-32-40", resize_test(32, 40, 0, false, false),
         before, 0);

  before = report_total();
  record(&suite, "realloc-grow-32-4096",
         resize_test(32, 4096, 0, false, false), before, 0);

  before = report_total();
  record(&suite, "realloc-shrink-48-32",
         resize_test(48, 32, 0, false, false), before, 0);

  before = report_total();
  record(&suite, "realloc-boundary-steps", steps_test(), before, 0);

  before = report_total();
  record(&suite, "realloc-move", resize_test(32, 8192, 0, true, false),
         before, 0);

  before = report_total();
  record(&suite, "realloc-null-zero", zero_test(), before, 0);

  before = report_total();
  record(&suite, "realloc-fail-rollback", rollback_test(), before, 0);

  for (align = 8; align <= 256; align *= 2)
    {
      snprintf(name, sizeof(name), "memalign-%zu", align);
      before = report_total();
      record(&suite, name, capacity_test(align), before, 0);
    }

  before = report_total();
  record(&suite, "memalign-realloc", resize_test(37, 100, 64, false, false),
         before, 0);

  before = report_total();
  record(&suite, "malloc-size", capacity_test(0), before, 0);

  before = report_total();
  record(&suite, "odd-sizes", odd_test(), before, 0);

  before = report_total();
  record(&suite, "fifo-churn",
         churn(32, 1) && churn(32, CHURN_MAX) ? TEST_PASS : TEST_FAIL,
         before, 0);

  before = report_total();
  record(&suite, "true-positive", resize_test(32, 64, 0, false, true),
         before, 1);

  mm_kfence_stats();
  printf("KFENCE LEGAL SUMMARY pass=%d/%d skip=%d\n",
         suite.passed, suite.total, suite.skipped);
  return suite.passed == suite.total ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Run on a quiet test image.  Check both the retained payload and the
 * largest available chunk before starting the positive control.
 */

static int kfence_oom(void)
{
  FAR unsigned char *blocks[OOM_BLOCKS];
  FAR void *hold;
  FAR void *retry;
  struct mallinfo mi;
  size_t held;
  size_t size;
  unsigned int before[NFAULTS];
  unsigned int after[NFAULTS];
  unsigned int drained;
  unsigned int total;
  bool pass;
  int i;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1)
    {
      printf("KFENCE OOM SUMMARY verdict=SKIP (full tracking required)\n");
      return EXIT_FAILURE;
    }

  for (i = 0; i < OOM_BLOCKS; i++)
    {
      blocks[i] = malloc(OOM_SIZE);
      if (blocks[i] == NULL || !mm_kfence_is_tracked(blocks[i]))
        {
          printf("KFENCE OOM SUMMARY verdict=FAIL stage=fill i=%d\n", i);
          for (; i >= 0; i--)
            {
              free(blocks[i]);
            }

          return EXIT_FAILURE;
        }

      memset(blocks[i], 0x40 + i, OOM_SIZE);
    }

  for (i = 0; i < OOM_BLOCKS; i++)
    {
      test_release(blocks[i]);
    }

  mm_kfence_oom_stats(&drained, &held);
  mi = mallinfo();
  printf("KFENCE OOM filled blocks=%d size=%d qbytes=%zu "
         "largest_free=%d\n", OOM_BLOCKS, OOM_SIZE, held, mi.mxordblk);
  if (held != OOM_BLOCKS * OOM_SIZE || mi.mxordblk < 1024 * 1024)
    {
      printf("KFENCE OOM SUMMARY verdict=SKIP (budget or heap size)\n");
      return EXIT_FAILURE;
    }

  /* Leave about 256 KiB.  Fragmentation or an early drain can invalidate
   * the setup, so verify it before testing the 384 KiB allocation.
   */

  size = mi.mxordblk - 256 * 1024;
  hold = malloc(size);
  if (hold == NULL)
    {
      printf("KFENCE OOM SUMMARY verdict=FAIL stage=hold\n");
      return EXIT_FAILURE;
    }

  mi = mallinfo();
  printf("KFENCE OOM hold=%zu largest_free=%d retry_size=%d\n",
         size, mi.mxordblk, OOM_RETRY);
  mm_kfence_oom_stats(&total, &held);
  if (mi.mxordblk >= OOM_RETRY || total != drained ||
      held != OOM_BLOCKS * OOM_SIZE)
    {
      free(hold);
      printf("KFENCE OOM SUMMARY verdict=SKIP (heap layout)\n");
      return EXIT_FAILURE;
    }

  reports(before);
  test_write(blocks[0], 100);
  retry = malloc(OOM_RETRY);
  if (retry != NULL)
    {
      memset(retry, 0xa5, OOM_RETRY);
    }

  reports(after);
  mm_kfence_oom_stats(&total, NULL);
  pass = retry != NULL && total != drained &&
         after[UAF] - before[UAF] == 1 &&
         after[OVERFLOW] == before[OVERFLOW] &&
         after[DOUBLE_FREE] == before[DOUBLE_FREE];
  printf("KFENCE OOM SUMMARY retry=%s oom_drained_delta=%u "
         "uaf_delta=%u overflow_delta=%u doublefree_delta=%u "
         "verdict=%s\n", retry != NULL ? "ok" : "null", total - drained,
         after[UAF] - before[UAF], after[OVERFLOW] - before[OVERFLOW],
         after[DOUBLE_FREE] - before[DOUBLE_FREE], pass ? "PASS" : "FAIL");
  free(retry);
  free(hold);
  return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* First force clean evictions.  The positive control changes only the
 * tail of a quarantined block, leaving the saved payload intact.
 */

static int kfence_evict(void)
{
  FAR unsigned char *victim;
  unsigned int before[NFAULTS];
  unsigned int clean[NFAULTS];
  unsigned int planted[NFAULTS];
  unsigned int after[NFAULTS];
  size_t held;
  bool pass;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1)
    {
      printf("KFENCE EVICT SUMMARY verdict=SKIP (full tracking required)\n");
      return EXIT_FAILURE;
    }

  reports(before);
  if (!churn(64, CHURN_MAX))
    {
      printf("KFENCE EVICT SUMMARY verdict=FAIL stage=fill\n");
      return EXIT_FAILURE;
    }

  reports(clean);
  printf("KFENCE EVICT legal churn=%d overflow_delta=%u "
         "uaf_delta=%u doublefree_delta=%u\n", CHURN_MAX,
         clean[OVERFLOW] - before[OVERFLOW], clean[UAF] - before[UAF],
         clean[DOUBLE_FREE] - before[DOUBLE_FREE]);

  victim = malloc(EVICT_SIZE);
  if (victim == NULL || !mm_kfence_is_tracked(victim))
    {
      free(victim);
      printf("KFENCE EVICT SUMMARY verdict=FAIL stage=track\n");
      return EXIT_FAILURE;
    }

  memset(victim, 0x41, EVICT_SIZE);
  printf("KFENCE EVICT victim addr=%p size=%d\n", victim, EVICT_SIZE);
  test_release(victim);
  mm_kfence_oom_stats(NULL, &held);
  if (held < EVICT_SIZE)
    {
      printf("KFENCE EVICT SUMMARY verdict=SKIP (quarantine budget)\n");
      return EXIT_FAILURE;
    }

  test_write(victim, EVICT_SIZE);
  reports(planted);
  printf("KFENCE EVICT planted overflow_delta=%u\n",
         planted[OVERFLOW] - clean[OVERFLOW]);
  if (!churn(64, CHURN_MAX))
    {
      printf("KFENCE EVICT SUMMARY verdict=FAIL stage=eviction\n");
      return EXIT_FAILURE;
    }

  reports(after);
  pass = clean[OVERFLOW] == before[OVERFLOW] &&
         clean[UAF] == before[UAF] &&
         clean[DOUBLE_FREE] == before[DOUBLE_FREE] &&
         planted[OVERFLOW] == clean[OVERFLOW] &&
         after[OVERFLOW] - clean[OVERFLOW] == 1 &&
         after[UAF] == clean[UAF] &&
         after[DOUBLE_FREE] == clean[DOUBLE_FREE];
  printf("KFENCE EVICT SUMMARY legal_delta=%u/%u/%u "
         "evict_overflow_delta=%u uaf_delta=%u doublefree_delta=%u "
         "verdict=%s\n", clean[OVERFLOW] - before[OVERFLOW],
         clean[UAF] - before[UAF], clean[DOUBLE_FREE] - before[DOUBLE_FREE],
         after[OVERFLOW] - clean[OVERFLOW], after[UAF] - clean[UAF],
         after[DOUBLE_FREE] - clean[DOUBLE_FREE], pass ? "PASS" : "FAIL");
  return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}

#ifndef CONFIG_DISABLE_PTHREAD
static unsigned int conc_rand(FAR unsigned int *seed)
{
  *seed = *seed * 1103515245u + 12345u;
  return (*seed >> 16) & 0x7fff;
}

static bool conc_matches(FAR const struct conc_block_s *block)
{
  FAR const volatile unsigned char *p = block->data;
  size_t i;

  for (i = 0; i < block->size; i++)
    {
      if (p[i] != block->pattern)
        {
          return false;
        }
    }

  return true;
}

static void conc_release(FAR struct conc_block_s *block,
                         FAR unsigned int *errors)
{
  if (!conc_matches(block))
    {
      (*errors)++;
    }

  free(block->data);
  block->data = NULL;
  block->size = 0;
}

/* For a resize, check the prefix before installing the next pattern. */

static void conc_fill(FAR struct conc_worker_s *worker,
                      FAR struct conc_block_s *block, size_t size,
                      size_t align, unsigned char pattern)
{
  FAR void *p;

  if (align != 0)
    {
      p = memalign(align, size);
    }
  else if (block->data == NULL)
    {
      p = malloc(size);
    }
  else
    {
      p = realloc(block->data, size);
    }

  if (p == NULL)
    {
      worker->fails++;
      return;
    }

  block->data = p;
  if (block->size > size)
    {
      block->size = size;
    }

  if ((align != 0 && (uintptr_t)p % align != 0) ||
      !conc_matches(block))
    {
      worker->errors++;
    }

  memset(p, pattern, size);
  block->size = size;
  block->pattern = pattern;
  block->owner = worker->id;
  worker->ops++;
}

static void conc_step(FAR struct conc_worker_s *worker, int i)
{
  FAR struct conc_run_s *run = worker->run;
  FAR struct conc_block_s *block = &worker->ring[i % CONC_RING];
  FAR unsigned int *seed = &worker->seed;
  unsigned char pattern = 0x30 + 7 * worker->id + (i & 31);
  unsigned int op = conc_rand(seed) % 10;
  size_t size;

  if (op < 4)
    {
      if (block->data != NULL)
        {
          conc_release(block, &worker->errors);
          worker->ops++;
        }

      conc_fill(worker, block, 8 + conc_rand(seed) % 505, 0, pattern);
    }
  else if (op < 6)
    {
      size = block->data == NULL ? 32 + conc_rand(seed) % 97 :
             8 + conc_rand(seed) % 1017;
      conc_fill(worker, block, size, 0, pattern);
    }
  else if (op < 8)
    {
      struct conc_block_s temp =
      {
        0
      };

      size_t align = (size_t)16 << (conc_rand(seed) % 4);

      conc_fill(worker, &temp, 37 + conc_rand(seed) % 200, align,
                pattern);
      if (temp.data != NULL)
        {
          conc_release(&temp, &worker->errors);
        }
    }
  else
    {
      /* Only count transfers between different workers. */

      block = &run->shared[conc_rand(seed) % CONC_SHARED];
      pthread_mutex_lock(&run->lock);
      if (block->data == NULL)
        {
          conc_fill(worker, block, 24 + conc_rand(seed) % 233, 0,
                    pattern);
        }
      else
        {
          if (block->owner != worker->id)
            {
              worker->handoffs++;
            }

          conc_release(block, &worker->errors);
          worker->ops++;
        }

      pthread_mutex_unlock(&run->lock);
    }
}

static FAR void *conc_worker(FAR void *arg)
{
  FAR struct conc_worker_s *worker = arg;
  FAR struct conc_run_s *run = worker->run;
  unsigned int tracked = 0;
  int i;

  /* The caller opens the gate only after creating all six workers. */

  pthread_rwlock_rdlock(&run->gate);
  if (!run->ready)
    {
      goto done;
    }

  for (i = 0; i < CONC_ITERS; i++)
    {
      /* Isolate each existing positive control from competing frees. */

      if (i == CONC_ITERS / 2 && worker->id < NFAULTS)
        {
          pthread_rwlock_unlock(&run->gate);
          pthread_rwlock_wrlock(&run->gate);
          if (!inject_one(worker->id, &tracked) || tracked != 1)
            {
              worker->errors++;
            }

          pthread_rwlock_unlock(&run->gate);
          pthread_rwlock_rdlock(&run->gate);
        }

      conc_step(worker, i);
      if ((i & 7) == 7)
        {
          pthread_rwlock_unlock(&run->gate);
          sched_yield();
          pthread_rwlock_rdlock(&run->gate);
        }
    }

  for (i = 0; i < CONC_RING; i++)
    {
      if (worker->ring[i].data != NULL)
        {
          conc_release(&worker->ring[i], &worker->errors);
        }
    }

done:
  pthread_rwlock_unlock(&run->gate);
  __atomic_store_n(&worker->finished, true, __ATOMIC_RELEASE);
  return worker;
}

static int kfence_conc(void)
{
  FAR struct conc_worker_s *worker;
  FAR struct conc_run_s *run;
  pthread_t threads[CONC_TASKS];
  pthread_attr_t attr;
  unsigned int before[NFAULTS];
  unsigned int delta[NFAULTS];
  unsigned int errors = 0;
  unsigned int fails = 0;
  unsigned int ops = 0;
  unsigned int handoffs = 0;
  int result = EXIT_FAILURE;
  int count;
  int i;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1)
    {
      printf("KFENCE CONC requires full tracking\n");
      return EXIT_FAILURE;
    }

  run = calloc(1, sizeof(*run));
  if (run == NULL)
    {
      return EXIT_FAILURE;
    }

  if (pthread_rwlock_init(&run->gate, NULL) != 0)
    {
      goto out;
    }

  if (pthread_mutex_init(&run->lock, NULL) != 0)
    {
      goto destroy_gate;
    }

  if (pthread_attr_init(&attr) != 0)
    {
      goto destroy_lock;
    }

  if (pthread_attr_setstacksize(&attr,
                                CONFIG_TESTING_KFENCE_STACKSIZE) != 0)
    {
      goto destroy_attr;
    }

  printf("KFENCE CONC start tasks=%d iters=%d\n", CONC_TASKS, CONC_ITERS);
  mm_kfence_stats();
  reports(before);
  pthread_rwlock_wrlock(&run->gate);
  for (count = 0; count < CONC_TASKS; count++)
    {
      worker = &run->workers[count];
      worker->run = run;
      worker->id = count;
      worker->seed = 12345u + count * 99991u;
      if (pthread_create(&threads[count], &attr, conc_worker, worker) != 0)
        {
          errors++;
          break;
        }
    }

  run->ready = count == CONC_TASKS;
  pthread_rwlock_unlock(&run->gate);
  for (i = 0; i < count; i++)
    {
      worker = &run->workers[i];
      if (pthread_join(threads[i], NULL) != 0)
        {
          /* Never drain shared slots while a worker still owns them. */

          errors++;
          while (!__atomic_load_n(&worker->finished, __ATOMIC_ACQUIRE))
            {
              usleep(1000);
            }

          pthread_detach(threads[i]);
        }

      errors += worker->errors;
      fails += worker->fails;
      ops += worker->ops;
      handoffs += worker->handoffs;
    }

  for (i = 0; i < CONC_SHARED; i++)
    {
      if (run->shared[i].data != NULL)
        {
          conc_release(&run->shared[i], &errors);
        }
    }

  if (!churn(48, CHURN_MAX))
    {
      fails++;
    }

  reports(delta);
  mm_kfence_stats();
  printf("KFENCE CONC handoffs=%u\n", handoffs);
  for (i = 0; i < NFAULTS; i++)
    {
      delta[i] -= before[i];
    }

  if (errors == 0 && fails == 0 && handoffs > 0 &&
      delta[OVERFLOW] == 1 && delta[UAF] == 1 && delta[DOUBLE_FREE] == 1)
    {
      result = EXIT_SUCCESS;
    }

  printf("KFENCE CONC SUMMARY tasks=%d iters=%d ops=%u "
         "errors=%u alloc_fails=%u overflow_delta=%u "
         "uaf_delta=%u doublefree_delta=%u verdict=%s\n",
         count, CONC_ITERS, ops, errors, fails, delta[OVERFLOW],
         delta[UAF], delta[DOUBLE_FREE],
         result == EXIT_SUCCESS ? "PASS" : "FAIL");

destroy_attr:
  pthread_attr_destroy(&attr);
destroy_lock:
  pthread_mutex_destroy(&run->lock);
destroy_gate:
  pthread_rwlock_destroy(&run->gate);
out:
  free(run);
  return result;
}
#endif

#ifdef CONFIG_MM_KFENCE_LEAK

/* Keep both allocation sites visible to the unwinder. A volatile local
 * after malloc also prevents a tail call in optimized builds.
 */

static noinline_function FAR void *leak_demo_cache_alloc(void)
{
  FAR void * volatile p = malloc(64);

  return p;
}

static noinline_function FAR void *leak_demo_leak_alloc(int i)
{
  FAR void * volatile p = malloc(64 + i * 32);

  return p;
}

/* Take the baseline while the allocating task is still alive. */

static bool leak_demo_grow(FAR void **growing, bool exit_early)
{
  int i;

  for (i = 0; i < GROW_SIZE; i++)
    {
      if (i == GROW_SIZE / 2)
        {
          mm_kfence_leak_scan();
          if (!exit_early && usleep(2200000) != 0)
            {
              return false;
            }
        }

      growing[i] = leak_demo_leak_alloc(i);
      if (growing[i] == NULL || !mm_kfence_is_tracked(growing[i]))
        {
          return false;
        }
    }

  return true;
}

#ifndef CONFIG_DISABLE_PTHREAD
static FAR void *leak_edemo_worker(FAR void *arg)
{
#if CONFIG_TASK_NAME_SIZE > 0
  pthread_setname_np(pthread_self(), "kfence-edemo");
#endif

  return leak_demo_grow(arg, true) ? arg : NULL;
}
#endif

static int kfence_leak_demo(bool exited)
{
  FAR void *cache[CACHE_SIZE] =
  {
    NULL
  };

  FAR void *growing[GROW_SIZE] =
  {
    NULL
  };

  int result = EXIT_FAILURE;
  int i;

  mm_kfence_leak_start(-1);
  for (i = 0; i < CACHE_SIZE; i++)
    {
      cache[i] = leak_demo_cache_alloc();
      if (cache[i] == NULL || !mm_kfence_is_tracked(cache[i]))
        {
          goto out;
        }
    }

#ifndef CONFIG_DISABLE_PTHREAD
  if (exited)
    {
      FAR void *ret;
      pthread_t tid;

      /* Join before the second scan.  The caller owns the blocks
       * until observation stops, even after the worker has exited.
       */

      if (pthread_create(&tid, NULL, leak_edemo_worker, growing) != 0 ||
          pthread_join(tid, &ret) != 0 || ret != growing ||
          usleep(2200000) != 0)
        {
          goto out;
        }
    }
  else
#endif
  if (!leak_demo_grow(growing, false))
    {
      goto out;
    }

  mm_kfence_leak_scan();
  result = EXIT_SUCCESS;

out:
  mm_kfence_leak_stop();
  for (i = 0; i < CACHE_SIZE; i++)
    {
      free(cache[i]);
    }

  for (i = 0; i < GROW_SIZE; i++)
    {
      free(growing[i]);
    }

  printf("KFENCE LEAK %s %s\n", exited ? "EDEMO" : "DEMO",
         result == EXIT_SUCCESS ? "DONE" :
         "ABORT (check allocations, sampling and sleep)");
  return result;
}

/* Keep the same call sites across all three allocation rounds. */

static noinline_function bool leak_gdemo_alloc(FAR void **blocks,
                                               int first, int last,
                                               int base)
{
  int i;

  GDEMO_EIGHT(0);
  GDEMO_EIGHT(8);
  GDEMO_EIGHT(16);
  GDEMO_EIGHT(24);
  GDEMO_EIGHT(32);
  GDEMO_EIGHT(40);
  GDEMO_EIGHT(48);
  GDEMO_EIGHT(56);
  GDEMO_EIGHT(64);
  GDEMO_EIGHT(72);
  GDEMO_EIGHT(80);
  GDEMO_EIGHT(88);
  GDEMO_EIGHT(96);
  GDEMO_EIGHT(104);
  GDEMO_EIGHT(112);
  GDEMO_EIGHT(120);
  GDEMO_SITE(128);

  for (i = first; i < last; i++)
    {
      if (blocks[i] == NULL || !mm_kfence_is_tracked(blocks[i]))
        {
          return false;
        }
    }

  return true;
}

static void leak_gdemo_scan(int scan)
{
  printf("KFENCE LEAK GDEMO scan%d\n", scan);
  mm_kfence_leak_scan();
}

static int kfence_leak_gdemo(void)
{
  FAR void **blocks;
  int result = EXIT_FAILURE;
  int i;

  /* Keep the pointer array off the task stack and outside the scan. */

  blocks = calloc(GDEMO_BLOCKS, sizeof(*blocks));
  if (blocks == NULL)
    {
      printf("KFENCE LEAK GDEMO ABORT (pointer array)\n");
      return EXIT_FAILURE;
    }

  /* Approach the group limit from below, then exceed it by one. */

  mm_kfence_leak_start(-1);
  if (!leak_gdemo_alloc(blocks, 0, 127, 64))
    {
      goto out;
    }

  leak_gdemo_scan(1);
  if (!leak_gdemo_alloc(blocks, 127, 128, 64))
    {
      goto out;
    }

  leak_gdemo_scan(2);
  if (!leak_gdemo_alloc(blocks, 128, GDEMO_SITES, 64))
    {
      goto out;
    }

  leak_gdemo_scan(3);

  /* Grow every group after the age threshold.  Without more allocations,
   * the fifth scan should still show the next five pending warnings.
   */

  if (usleep(2200000) != 0 ||
      !leak_gdemo_alloc(blocks + GDEMO_SITES, 0, GDEMO_SITES, 256))
    {
      goto out;
    }

  leak_gdemo_scan(4);
  leak_gdemo_scan(5);

  /* Grow again.  Only the ten groups already shown should be suppressed. */

  if (!leak_gdemo_alloc(blocks + 2 * GDEMO_SITES, 0, GDEMO_SITES, 512))
    {
      goto out;
    }

  leak_gdemo_scan(6);
  result = EXIT_SUCCESS;

out:
  mm_kfence_leak_stop();
  for (i = 0; i < GDEMO_BLOCKS; i++)
    {
      free(blocks[i]);
    }

  free(blocks);
  printf("KFENCE LEAK GDEMO %s\n", result == EXIT_SUCCESS ? "DONE" :
         "ABORT (check allocations, sampling and sleep)");
  return result;
}

/* Use distinct marker stores so that optimization cannot fold these
 * equal-size allocation sites into one function.  The stable group uses
 * the existing cache allocator.
 */

static noinline_function FAR void *leak_sdemo_backlog_alloc(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x52;
      p[1] = 0x52;
    }

  return p;
}

static noinline_function FAR void *leak_sdemo_warmup_alloc(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x53;
      p[1] = 0x53;
      p[2] = 0x53;
    }

  return p;
}

/* Keep the average allocation size constant.  Only the backlog grows
 * over both intervals.  The warmup group shrinks after the second scan.
 */

static int kfence_leak_sdemo(void)
{
  FAR void *stable[CACHE_SIZE] =
  {
    NULL
  };

  FAR void *backlog[SDEMO_BACKLOG] =
  {
    NULL
  };

  FAR void *warmup[SDEMO_WARMUP] =
  {
    NULL
  };

  int result = EXIT_FAILURE;
  int scan;
  int i;

  mm_kfence_leak_start(-1);
  for (i = 0; i < CACHE_SIZE; i++)
    {
      stable[i] = leak_demo_cache_alloc();
      if (stable[i] == NULL || !mm_kfence_is_tracked(stable[i]))
        {
          goto out;
        }
    }

  for (scan = 1; scan <= 3; scan++)
    {
      for (i = (scan - 1) * 10; i < scan * 10; i++)
        {
          backlog[i] = leak_sdemo_backlog_alloc();
          if (backlog[i] == NULL || !mm_kfence_is_tracked(backlog[i]))
            {
              goto out;
            }
        }

      if (scan < 3)
        {
          int limit = scan == 1 ? 4 : SDEMO_WARMUP;

          for (i = scan == 1 ? 0 : 4; i < limit; i++)
            {
              warmup[i] = leak_sdemo_warmup_alloc();
              if (warmup[i] == NULL || !mm_kfence_is_tracked(warmup[i]))
                {
                  goto out;
                }
            }
        }
      else
        {
          for (i = SDEMO_WARMUP / 2; i < SDEMO_WARMUP; i++)
            {
              free(warmup[i]);
              warmup[i] = NULL;
            }
        }

      printf("KFENCE LEAK SDEMO scan%d\n", scan);
      mm_kfence_leak_scan();
      if (scan == 1 && usleep(2200000) != 0)
        {
          goto out;
        }
    }

  result = EXIT_SUCCESS;

out:
  mm_kfence_leak_stop();
  for (i = 0; i < CACHE_SIZE; i++)
    {
      free(stable[i]);
    }

  for (i = 0; i < SDEMO_BACKLOG; i++)
    {
      free(backlog[i]);
    }

  for (i = 0; i < SDEMO_WARMUP; i++)
    {
      free(warmup[i]);
    }

  printf("KFENCE LEAK SDEMO %s\n", result == EXIT_SUCCESS ? "DONE" :
         "ABORT (check allocations, sampling and sleep)");
  return result;
}

static long long leak_bench_us(void)
{
  struct timespec ts;

  if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
    {
      return -1;
    }

  return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* Time the whole scan, including GROUP lines and the scan summary. */

static bool leak_bench_scans(FAR const char *name)
{
  long long samples[BENCH_SCANS];
  long long start;
  long long end;
  int i;
  int j;

  for (i = 0; i < BENCH_SCANS; i++)
    {
      start = leak_bench_us();
      if (start < 0)
        {
          return false;
        }

      mm_kfence_leak_scan();
      end = leak_bench_us();
      if (end < start || end - start > UINT32_MAX)
        {
          return false;
        }

      /* Insert this measurement in order outside the timed region. */

      for (j = i; j > 0 && samples[j - 1] > end - start; j--)
        {
          samples[j] = samples[j - 1];
        }

      samples[j] = end - start;
    }

  printf("KFENCE LEAKBENCH %s runs=%d min_us=%lu "
         "median_us=%lu max_us=%lu\n", name, BENCH_SCANS,
         (unsigned long)samples[0], (unsigned long)samples[BENCH_SCANS / 2],
         (unsigned long)samples[BENCH_SCANS - 1]);
  return true;
}

static int kfence_leak_bench(void)
{
  FAR void **blocks;
  long long total = 0;
  long long start;
  long long end;
  bool complete = false;
  int i;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1)
    {
      printf("KFENCE LEAKBENCH requires full tracking\n");
      return EXIT_FAILURE;
    }

  blocks = calloc(BENCH_SITES * BENCH_PER_SITE, sizeof(*blocks));
  if (blocks == NULL)
    {
      printf("KFENCE LEAKBENCH ABORT (pointer array)\n");
      return EXIT_FAILURE;
    }

  printf("KFENCE LEAKBENCH start (times include console printing)\n");
  mm_kfence_leak_start(-1);
  if (!leak_bench_scans("scan_empty"))
    {
      goto out;
    }

  /* Reuse the first 128 distinct sites for six rounds of allocations. */

  for (i = 0; i < BENCH_PER_SITE; i++)
    {
      if (!leak_gdemo_alloc(blocks + i * BENCH_SITES, 0, BENCH_SITES,
                            64 + 16 * i))
        {
          goto out;
        }
    }

  printf("KFENCE LEAKBENCH allocated sites=%d per_site=%d objects=%d\n",
         BENCH_SITES, BENCH_PER_SITE, BENCH_SITES * BENCH_PER_SITE);
  complete = leak_bench_scans("scan_128groups_768objects");

out:
  mm_kfence_leak_stop();
  for (i = 0; i < BENCH_SITES * BENCH_PER_SITE; i++)
    {
      free(blocks[i]);
    }

  free(blocks);
  if (!complete)
    {
      printf("KFENCE LEAKBENCH ABORT (clock, allocation or tracking)\n");
      return EXIT_FAILURE;
    }

  for (i = 0; i < BENCH_PAIRS; i++)
    {
      start = leak_bench_us();
      mm_kfence_leak_start(-1);
      mm_kfence_leak_stop();
      end = leak_bench_us();
      if (start < 0 || end < start || end - start > UINT32_MAX)
        {
          printf("KFENCE LEAKBENCH ABORT (clock)\n");
          return EXIT_FAILURE;
        }

      total += end - start;
    }

  printf("KFENCE LEAKBENCH start_stop_pair runs=%d "
         "avg_us=%lu (includes two console lines)\n",
         BENCH_PAIRS, (unsigned long)(total / BENCH_PAIRS));
  printf("KFENCE LEAKBENCH DONE\n");
  return EXIT_SUCCESS;
}

#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int count = 100;
#ifdef CONFIG_MM_KFENCE_LEAK
  int pid = -1;
#endif

  if (argc == 2 && strcmp(argv[1], "stats") == 0)
    {
      mm_kfence_stats();
      mm_kfence_objects();
      printf("KFENCE STATS DONE\n");
      return EXIT_SUCCESS;
    }

  if (argc == 2 && strcmp(argv[1], "cases") == 0)
    {
      return kfence_cases();
    }

  if (argc == 2 && strcmp(argv[1], "legal") == 0)
    {
      return kfence_legal();
    }

  if (argc == 2 && strcmp(argv[1], "oom") == 0)
    {
      return kfence_oom();
    }

  if (argc == 2 && strcmp(argv[1], "evict") == 0)
    {
      return kfence_evict();
    }

  if ((argc == 2 || argc == 3) && strcmp(argv[1], "inject") == 0 &&
      (argc == 2 || parse_number(argv[2], 1, INJECT_MAX, &count)))
    {
      return kfence_inject(count);
    }

#ifndef CONFIG_DISABLE_PTHREAD
  if (argc == 2 && strcmp(argv[1], "conc") == 0)
    {
      return kfence_conc();
    }
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
  if (argc == 2 && strcmp(argv[1], "leak-bench") == 0)
    {
      return kfence_leak_bench();
    }

  if (argc == 2 && strcmp(argv[1], "leak-demo") == 0)
    {
      return kfence_leak_demo(false);
    }

  if (argc == 2 && strcmp(argv[1], "leak-gdemo") == 0)
    {
      return kfence_leak_gdemo();
    }

  if (argc == 2 && strcmp(argv[1], "leak-sdemo") == 0)
    {
      return kfence_leak_sdemo();
    }

#ifndef CONFIG_DISABLE_PTHREAD
  if (argc == 2 && strcmp(argv[1], "leak-edemo") == 0)
    {
      return kfence_leak_demo(true);
    }
#endif

  if (argc >= 3 && strcmp(argv[1], "leak") == 0)
    {
      if (strcmp(argv[2], "start") == 0 &&
          (argc == 3 ||
           (argc == 4 && parse_number(argv[3], 0, INT_MAX, &pid))))
        {
          mm_kfence_leak_start(pid);
          return EXIT_SUCCESS;
        }

      if (argc == 3 && strcmp(argv[2], "scan") == 0)
        {
          mm_kfence_leak_scan();
          return EXIT_SUCCESS;
        }

      if (argc == 3 && strcmp(argv[2], "stop") == 0)
        {
          mm_kfence_leak_stop();
          return EXIT_SUCCESS;
        }
    }
#endif

  printf("Usage: kfence stats | legal | cases | oom | evict | "
         "inject [1..%d]\n", INJECT_MAX);
#ifndef CONFIG_DISABLE_PTHREAD
  printf("       kfence conc\n");
#endif
#ifdef CONFIG_MM_KFENCE_LEAK
  printf("       kfence leak start [pid] | leak scan | leak stop\n");
  printf("       kfence leak-demo | leak-gdemo | leak-sdemo | leak-bench\n");
#ifndef CONFIG_DISABLE_PTHREAD
  printf("       kfence leak-edemo\n");
#endif
#endif
  return EXIT_FAILURE;
}
