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

#define INJECT_MAX       1000
#define INJECT_BATCH     16
#define INJECT_UAF_SIZE  48
#define INJECT_FLUSH_MAX 200000
#define CHURN_MAX  40
#define CACHE_SIZE 8
#define GROW_SIZE  20
#define OOM_BLOCKS 32
#define OOM_SIZE   16384
#define OOM_RETRY  (384 * 1024)
#define EVICT_SIZE 32
#define REPORT_SIZE      512
#define PRESSURE_HOLD    1400
#define PRESSURE_SIZE    48
#define PRESSURE_CHURN   20000
#define PRESSURE_RECENT  64
#define LATENCY_SAMPLES  10000
#define LATENCY_WARMUP   2000

#ifndef CONFIG_DISABLE_PTHREAD
#  define CONC_TASKS   6
#  define CONC_MAX     16
#  define CONC_ITERS   3000
#  define CONC_RING    16
#  define CONC_SHARED  64
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
#  define GDEMO_SITES  129
#  define GDEMO_BLOCKS (3 * GDEMO_SITES)
#  define SDEMO_BACKLOG 30
#  define SDEMO_WARMUP  16
#  define CDEMO_WARMUP  20
#  define BENCH_SITES    128
#  define BENCH_PER_SITE 6
#  define BENCH_SCANS    5
#  define BENCH_PAIRS    20
#  define FDEMO_SITES    17
#  define OFFBENCH_ITERS 100000
#  define OFFBENCH_RUNS  3
#  define CALIB_SHAPES   5
#  define CALIB_SCANS    3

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

struct inject_s
{
  unsigned int tracked;
  unsigned int attributed;
  unsigned int immediate;
  unsigned int flush;
};

#ifndef CONFIG_DISABLE_PTHREAD
#  ifdef CONFIG_MM_KFENCE_LEAK
struct leak_worker_s
{
  pthread_barrier_t barrier;
  FAR void *blocks[GROW_SIZE];
  int first;
  bool fixed;
  bool calibration;
};

struct calib_shape_s
{
  FAR const char *name;
  unsigned int count[CALIB_SCANS];
  unsigned int bytes[CALIB_SCANS];
  int expected[CALIB_SCANS];
  unsigned int first;
};

struct calib_result_s
{
  int score[CALIB_SCANS];
  unsigned int first;
};
#  endif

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
  struct conc_worker_s workers[CONC_MAX];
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

/* Keep one batch alive together so that a report's address is unique.
 * Capture the report sequence after allocation and before any control.
 * Never inject into an untracked allocation.
 */

static bool inject_batch(enum fault_e fault, int count, unsigned int base,
                         FAR struct inject_s *run)
{
  static const size_t sizes[NFAULTS] =
  {
    32, INJECT_UAF_SIZE, 24
  };

  static const int types[NFAULTS] =
  {
    MM_KFENCE_RPT_OVERFLOW, MM_KFENCE_RPT_UAF, MM_KFENCE_RPT_DOUBLEFREE
  };

  FAR unsigned char *blocks[INJECT_BATCH];
  uintptr_t targets[INJECT_BATCH];
  unsigned int counts[NFAULTS];
  unsigned int sequence;
  unsigned int iter = 0;
  unsigned int hits;
  int i;

  for (i = 0; i < count; i++)
    {
      blocks[i] = malloc(sizes[fault]);
      if (blocks[i] == NULL)
        {
          while (i > 0)
            {
              free(blocks[--i]);
            }

          return false;
        }

      memset(blocks[i], 0x5a, sizes[fault]);
      targets[i] = mm_kfence_is_tracked(blocks[i]) ?
                   (uintptr_t)blocks[i] : 0;
    }

  sequence = mm_kfence_report_seq();
  for (i = 0; i < count; i++)
    {
      if (targets[i] == 0)
        {
          free(blocks[i]);
          continue;
        }

      run->tracked++;
      if (fault == OVERFLOW)
        {
          test_write(blocks[i], sizes[fault]);
        }

      test_release(blocks[i]);
      if (fault == UAF)
        {
          test_write(blocks[i], 10);
        }
      else if (fault == DOUBLE_FREE)
        {
          test_release(blocks[i]);
        }
    }

  /* At the final batch this includes reports from earlier flushes.
   * A sampled release may not evict a target for many allocations.
   */

  reports(counts);
  hits = counts[fault] - base;
  run->immediate = hits;
  while (hits < run->tracked && iter < INJECT_FLUSH_MAX)
    {
      for (i = 0; i < 64 && iter < INJECT_FLUSH_MAX; i++, iter++)
        {
          FAR void *p = malloc(48);

          if (p == NULL)
            {
              return false;
            }

          memset(p, 0x44, 48);
          test_release(p);
        }

      reports(counts);
      hits = counts[fault] - base;
    }

  run->flush += iter;
  for (i = 0; i < count; i++)
    {
      if (targets[i] != 0 &&
          mm_kfence_report_match((FAR void *)targets[i], types[fault],
                                 sequence) == 1)
        {
          run->attributed++;
        }
    }

  return true;
}

static int kfence_inject(int count)
{
  static FAR const char * const names[] =
  {
    "overflow", "uaf", "doublefree"
  };

  struct inject_s run;
  unsigned int before[NFAULTS];
  unsigned int after[NFAULTS];
  unsigned int hits;
  unsigned int rate;
  int result = EXIT_SUCCESS;
  int fault;
  int batch;
  int done;
  int i;
  bool ok;

  if (CONFIG_MM_KFENCE_QUARANTINE_BUDGET_BYTES < INJECT_UAF_SIZE)
    {
      printf("KFENCE INJECT requires a quarantine budget of at least "
             "%d bytes\n", INJECT_UAF_SIZE);
      return EXIT_FAILURE;
    }

  for (fault = 0; fault < NFAULTS; fault++)
    {
      memset(&run, 0, sizeof(run));
      reports(before);
      for (done = 0; done < count; done += batch)
        {
          batch = count - done;
          if (batch > INJECT_BATCH)
            {
              batch = INJECT_BATCH;
            }

          if (!inject_batch(fault, batch, before[fault], &run))
            {
              printf("KFENCE INJECT %s ALLOC FAIL batch=%d\n",
                     names[fault], done);
              return EXIT_FAILURE;
            }
        }

      reports(after);
      hits = after[fault] - before[fault];
      rate = hits * 1000 / count;
      ok = run.tracked != 0 && run.attributed == run.tracked;
      for (i = 0; i < NFAULTS; i++)
        {
          if (after[i] - before[i] != (i == fault ? run.tracked : 0))
            {
              ok = false;
            }
        }

      printf("KFENCE INJECT class=%s n=%d hits=%u hits_immediate=%u "
             "rate=%u.%u%% tracked=%u attributed=%u unmatched=%u "
             "flush=%u verdict=%s\n",
             names[fault], count, hits, run.immediate, rate / 10,
             rate % 10, run.tracked, run.attributed,
             run.tracked - run.attributed, run.flush, ok ? "PASS" : "FAIL");
      if (!ok)
        {
          result = EXIT_FAILURE;
        }
    }

  mm_kfence_stats();
  printf("KFENCE INJECT DONE verdict=%s\n",
         result == EXIT_SUCCESS ? "PASS" : "FAIL");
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

  unsigned int start[4];
  unsigned int end[4];
  unsigned int before;
  char name[32];
  size_t align;

  mm_kfence_realloc_stats(&start[0], &start[1], &start[2], &start[3]);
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

  mm_kfence_realloc_stats(&end[0], &end[1], &end[2], &end[3]);
  printf("KFENCE LEGAL realloc_paths inplace=%u move=%u "
         "fail=%u untracked=%u\n", end[0] - start[0], end[1] - start[1],
         end[2] - start[2], end[3] - start[3]);
  mm_kfence_stats();
  printf("KFENCE LEGAL SUMMARY pass=%d/%d skip=%d\n",
         suite.passed, suite.total, suite.skipped);
  return suite.passed == suite.total ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* The first released block must still have a fingerprint when the
 * allocation retry forces the quarantine to drain.
 */

static bool oom_config(void)
{
  return CONFIG_MM_KFENCE_SAMPLE_N == 1 &&
         CONFIG_MM_KFENCE_QUARANTINE_MAX == OOM_BLOCKS &&
         CONFIG_MM_KFENCE_FP_SLOTS >= OOM_BLOCKS &&
         CONFIG_MM_KFENCE_QUARANTINE_BUDGET_BYTES >= OOM_BLOCKS * OOM_SIZE;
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

  if (!oom_config())
    {
      printf("KFENCE OOM SUMMARY verdict=SKIP "
             "(requires full tracking and default quarantine limits)\n");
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

/* Compare the production offset rule with sampling only the last
 * allocation of each block. This measures coverage of the rule itself.
 */

static int kfence_phase(int n, int blocks)
{
  FAR unsigned int *hist;
  unsigned int high = 0;
  unsigned int low = UINT_MAX;
  unsigned int index;
  unsigned int total = 0;
  bool ok;
  int i;

  hist = calloc(n, sizeof(*hist));
  if (hist == NULL)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; i < blocks; i++)
    {
      index = mm_kfence_sample_offset(i, n);
      if (index >= (unsigned int)n)
        {
          free(hist);
          return EXIT_FAILURE;
        }

      hist[index]++;
    }

  for (i = 0; i < n; i++)
    {
      total += hist[i];
      if (hist[i] > high)
        {
          high = hist[i];
        }

      if (hist[i] < low)
        {
          low = hist[i];
        }

      if (n <= 20)
        {
          printf("KFENCE PHASE r=%d rotating_hits=%u fixed_hits=%d\n",
                 i, hist[i], i == n - 1 ? blocks : 0);
        }
    }

  free(hist);
  ok = total == (unsigned int)blocks && low > 0;
  printf("KFENCE PHASE SUMMARY n=%d blocks=%d "
         "rotating_min=%u rotating_max=%u rotating_total=%u "
         "expected_per_position=%d fixed_blind_positions=%d verdict=%s\n",
         n, blocks, low, high, total, blocks / n, n - 1,
         ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Compare the offset in the saved prefix with a write in the hashed
 * remainder. Verify report attribution here and inspect offsets in logs.
 */

static int kfence_report(void)
{
  FAR unsigned char *exact;
  FAR unsigned char *region;
  unsigned int before[NFAULTS];
  unsigned int after[NFAULTS];
  unsigned int seq;
  bool ok;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1 ||
      CONFIG_MM_KFENCE_QUARANTINE_MAX < 2 ||
      CONFIG_MM_KFENCE_QUARANTINE_BUDGET_BYTES < 2 * REPORT_SIZE)
    {
      printf("KFENCE REPORT SUMMARY verdict=SKIP "
             "(tracking or quarantine capacity)\n");
      return EXIT_FAILURE;
    }

  reports(before);
  exact = malloc(REPORT_SIZE);
  region = malloc(REPORT_SIZE);
  if (exact == NULL || region == NULL ||
      !mm_kfence_is_tracked(exact) || !mm_kfence_is_tracked(region))
    {
      free(exact);
      free(region);
      printf("KFENCE REPORT SUMMARY verdict=FAIL stage=track\n");
      return EXIT_FAILURE;
    }

  memset(exact, 0x41, REPORT_SIZE);
  memset(region, 0x42, REPORT_SIZE);
  printf("KFENCE REPORT exact addr=%p region addr=%p size=%d "
         "offset 10 (exact) and 300 (region)\n",
         exact, region, REPORT_SIZE);
  seq = mm_kfence_report_seq();
  test_release(exact);
  test_release(region);
  test_write(exact, 10);
  test_write(region, 300);
  ok = churn(64, CHURN_MAX);
  reports(after);
  ok = ok && after[UAF] - before[UAF] == 2 &&
       after[OVERFLOW] == before[OVERFLOW] &&
       after[DOUBLE_FREE] == before[DOUBLE_FREE] &&
       mm_kfence_report_match(exact, MM_KFENCE_RPT_UAF, seq) == 1 &&
       mm_kfence_report_match(region, MM_KFENCE_RPT_UAF, seq) == 1;
  printf("KFENCE REPORT SUMMARY uaf_delta=%u overflow_delta=%u "
         "doublefree_delta=%u verdict=%s\n", after[UAF] - before[UAF],
         after[OVERFLOW] - before[OVERFLOW],
         after[DOUBLE_FREE] - before[DOUBLE_FREE], ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static bool pressure_check(FAR const volatile unsigned char *p,
                           size_t size, unsigned char expected)
{
  size_t i;

  for (i = 0; i < size; i++)
    {
      if (p[i] != expected)
        {
          return false;
        }
    }

  return true;
}

/* Exceed the tracking capacity. Recycle addresses after checking all
 * live blocks. Remember address values only across calls to free().
 */

static int kfence_pressure(void)
{
  static const size_t sizes[] =
  {
    32, 48, 64, 96
  };

  uintptr_t recent[PRESSURE_RECENT] =
  {
    0
  };

  FAR unsigned char **blocks;
  FAR unsigned char *p;
  unsigned int before[NFAULTS];
  unsigned int after[NFAULTS];
  unsigned int dropped;
  unsigned int final;
  int tracked = 0;
  int held = 0;
  int errors = 0;
  int fails = 0;
  int reuse = 0;
  size_t size;
  bool ok;
  int i;
  int j;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1)
    {
      printf("KFENCE PRESSURE requires full tracking\n");
      return EXIT_FAILURE;
    }

  blocks = calloc(PRESSURE_HOLD, sizeof(*blocks));
  if (blocks == NULL)
    {
      return EXIT_FAILURE;
    }

  reports(before);
  mm_kfence_table_stats(&dropped, NULL, NULL);
  for (i = 0; i < PRESSURE_HOLD; i++)
    {
      blocks[i] = malloc(PRESSURE_SIZE);
      if (blocks[i] == NULL)
        {
          fails++;
          continue;
        }

      held++;
      memset(blocks[i], i, PRESSURE_SIZE);
      if (mm_kfence_is_tracked(blocks[i]))
        {
          tracked++;
        }
    }

  for (i = 0; i < PRESSURE_HOLD; i++)
    {
      if (blocks[i] != NULL && !pressure_check(blocks[i], PRESSURE_SIZE, i))
        {
          errors++;
        }
    }

  mm_kfence_table_stats(&final, NULL, NULL);
  printf("KFENCE PRESSURE hold=%d held=%d tracked_held=%d "
         "dropped_delta=%u alloc_fails=%d content_errors=%d\n",
         PRESSURE_HOLD, held, tracked, final - dropped, fails, errors);
  ok = final != dropped && tracked > 0 &&
       tracked <= CONFIG_MM_KFENCE_MAX_TRACK;
  for (i = 0; i < PRESSURE_HOLD; i++)
    {
      free(blocks[i]);
    }

  free(blocks);
  for (i = 0; i < PRESSURE_CHURN; i++)
    {
      size = sizes[i % 4];
      p = malloc(size);
      if (p == NULL)
        {
          fails++;
          continue;
        }

      for (j = 0; j < PRESSURE_RECENT; j++)
        {
          if (recent[j] == (uintptr_t)p)
            {
              reuse++;
              break;
            }
        }

      recent[i % PRESSURE_RECENT] = (uintptr_t)p;
      memset(p, 0x5a, size);
      if (!pressure_check(p, size, 0x5a))
        {
          errors++;
        }

      free(p);
    }

  reports(after);
  mm_kfence_table_stats(&final, NULL, NULL);
  ok = ok && fails == 0 && errors == 0 && reuse > 0 &&
       after[OVERFLOW] == before[OVERFLOW] && after[UAF] == before[UAF] &&
       after[DOUBLE_FREE] == before[DOUBLE_FREE];
  printf("KFENCE PRESSURE SUMMARY held=%d tracked_held=%d "
         "dropped_delta=%u churn=%d reuse_hits=%d "
         "alloc_fails=%d content_errors=%d report_delta=%u/%u/%u "
         "verdict=%s\n", held, tracked, final - dropped, PRESSURE_CHURN,
         reuse, fails, errors, after[OVERFLOW] - before[OVERFLOW],
         after[UAF] - before[UAF], after[DOUBLE_FREE] - before[DOUBLE_FREE],
         ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static long long latency_ns(void)
{
  struct timespec ts;

  if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
    {
      return -1;
    }

  return (long long)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int latency_compare(FAR const void *a, FAR const void *b)
{
  unsigned long x = *(FAR const unsigned long *)a;
  unsigned long y = *(FAR const unsigned long *)b;

  return (x > y) - (x < y);
}

static void latency_report(FAR const char *name, FAR unsigned long *samples)
{
  unsigned long long sum = 0;
  int i;

  qsort(samples, LATENCY_SAMPLES, sizeof(*samples), latency_compare);
  for (i = 0; i < LATENCY_SAMPLES; i++)
    {
      sum += samples[i];
    }

  printf("KFENCE LATENCY %s n=%d mean_ns=%lu p50_ns=%lu "
         "p99_ns=%lu max_ns=%lu\n", name, LATENCY_SAMPLES,
         (unsigned long)(sum / LATENCY_SAMPLES),
         samples[LATENCY_SAMPLES / 2],
         samples[LATENCY_SAMPLES * 99 / 100], samples[LATENCY_SAMPLES - 1]);
}

/* Hold the entire batch until the free pass.  This can exhaust tracking
 * slots even with full sampling.  Snapshot global counters outside the
 * timed loops and report raw times without subtracting clock overhead.
 */

static int kfence_latency(void)
{
  FAR unsigned long *samples;
  FAR void **blocks;
  FAR void *p;
  unsigned int tracked;
  unsigned int dropped;
  unsigned int final;
  unsigned int lost;
  long long start;
  long long end;
  int fails = 0;
  int result = EXIT_FAILURE;
  int i;

  samples = malloc(LATENCY_SAMPLES * sizeof(*samples));
  blocks = calloc(LATENCY_SAMPLES, sizeof(*blocks));
  if (samples == NULL || blocks == NULL)
    {
      printf("KFENCE LATENCY ABORT buffer alloc failed\n");
      goto out;
    }

  for (i = 0; i < LATENCY_WARMUP; i++)
    {
      p = malloc(64);
      if (p == NULL)
        {
          printf("KFENCE LATENCY ABORT warmup alloc failed\n");
          goto out;
        }

      *(FAR volatile unsigned char *)p = (unsigned char)i;
      free(p);
    }

  for (i = 0; i < LATENCY_SAMPLES; i++)
    {
      start = latency_ns();
      end = latency_ns();
      if (start < 0 || end < start || end - start > UINT32_MAX)
        {
          goto clock_error;
        }

      samples[i] = end - start;
    }

  latency_report("clock_pair", samples);
  mm_kfence_counters(&tracked, NULL, NULL, NULL);
  mm_kfence_table_stats(&dropped, NULL, NULL);
  for (i = 0; i < LATENCY_SAMPLES; i++)
    {
      start = latency_ns();
      blocks[i] = malloc(64);
      end = latency_ns();
      if (start < 0 || end < start || end - start > UINT32_MAX)
        {
          goto clock_error;
        }

      samples[i] = end - start;
      if (blocks[i] == NULL)
        {
          fails++;
        }
    }

  mm_kfence_counters(&final, NULL, NULL, NULL);
  mm_kfence_table_stats(&lost, NULL, NULL);
  latency_report("malloc64", samples);
  for (i = 0; i < LATENCY_SAMPLES; i++)
    {
      start = latency_ns();
      free(blocks[i]);
      end = latency_ns();
      blocks[i] = NULL;
      if (start < 0 || end < start || end - start > UINT32_MAX)
        {
          goto clock_error;
        }

      samples[i] = end - start;
    }

  latency_report("free64", samples);
  printf("KFENCE LATENCY coverage tracked_delta=%u dropped_delta=%u\n",
         final - tracked, lost - dropped);
  printf("KFENCE LATENCY SUMMARY samples=%d alloc_fails=%d verdict=%s\n",
         LATENCY_SAMPLES, fails, fails == 0 ? "PASS" : "FAIL");
  result = fails == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
  goto out;

clock_error:
  printf("KFENCE LATENCY ABORT invalid clock interval\n");
  for (i = 0; i < LATENCY_SAMPLES; i++)
    {
      free(blocks[i]);
    }

out:
  free(blocks);
  free(samples);
  return result;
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
  struct inject_s ctrl =
  {
    0
  };

  unsigned int counts[NFAULTS];
  int i;

  /* The caller opens the gate only after creating all workers. */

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
          reports(counts);
          if (!inject_batch(worker->id, 1, counts[worker->id], &ctrl) ||
              ctrl.tracked != 1 || ctrl.attributed != 1)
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

static int kfence_conc(int tasks)
{
  FAR struct conc_worker_s *worker;
  FAR struct conc_run_s *run;
  pthread_t threads[CONC_MAX];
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

  printf("KFENCE CONC start tasks=%d iters=%d\n", tasks, CONC_ITERS);
  mm_kfence_stats();
  reports(before);
  pthread_rwlock_wrlock(&run->gate);
  for (count = 0; count < tasks; count++)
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

  run->ready = count == tasks;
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

/* Validate each scan before accepting the overall demonstration. */

static bool leak_scan(FAR int *total, int expected)
{
  int warnings = mm_kfence_leak_scan();

  if (warnings < 0)
    {
      return false;
    }

  *total += warnings;
  return warnings == expected;
}

static int leak_verdict(FAR const char *name, int total,
                        int expected, bool ok)
{
  ok = ok && total == expected;
  printf("KFENCE LEAK %s DONE warnings=%d expect=%d verdict=%s\n",
         name, total, expected, ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static void leak_cleanup(FAR void **blocks, int count)
{
  int i;

  for (i = 0; i < count; i++)
    {
      free(blocks[i]);
      blocks[i] = NULL;
    }
}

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
          if (mm_kfence_leak_scan() != 0)
            {
              return false;
            }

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

  bool ok = false;
  int total = 0;
  int i;

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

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

  ok = leak_scan(&total, 1);

out:
  ok = mm_kfence_leak_stop() == 0 && ok;
  leak_cleanup(cache, CACHE_SIZE);
  leak_cleanup(growing, GROW_SIZE);
  return leak_verdict(exited ? "EDEMO" : "DEMO", total, 1, ok);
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

static int kfence_leak_gdemo(void)
{
  FAR void **blocks;
  int total = 0;
  bool ok = false;

  /* Keep the pointer array off the task stack and outside the scan. */

  blocks = calloc(GDEMO_BLOCKS, sizeof(*blocks));
  if (blocks == NULL)
    {
      printf("KFENCE LEAK GDEMO ABORT (pointer array)\n");
      return EXIT_FAILURE;
    }

  /* Approach the group limit from below, then exceed it by one. */

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      free(blocks);
      return EXIT_FAILURE;
    }

  if (!leak_gdemo_alloc(blocks, 0, 127, 64))
    {
      goto out;
    }

  if (!leak_scan(&total, 0) ||
      !leak_gdemo_alloc(blocks, 127, 128, 64) ||
      !leak_scan(&total, 0) ||
      !leak_gdemo_alloc(blocks, 128, GDEMO_SITES, 64) ||
      !leak_scan(&total, 0))
    {
      goto out;
    }

  /* Only five warnings can be shown at once. The next pass without
   * growth must preserve the other 123 pending warnings.
   */

  if (usleep(2200000) != 0 ||
      !leak_gdemo_alloc(blocks + GDEMO_SITES, 0, GDEMO_SITES, 256) ||
      !leak_scan(&total, 128) || !leak_scan(&total, 123) ||
      !leak_gdemo_alloc(blocks + 2 * GDEMO_SITES, 0, GDEMO_SITES, 512))
    {
      goto out;
    }

  ok = leak_scan(&total, 128);

out:
  ok = mm_kfence_leak_stop() == 0 && ok;
  leak_cleanup(blocks, GDEMO_BLOCKS);
  free(blocks);
  return leak_verdict("GDEMO", total, 379, ok);
}

static bool leak_fdemo_scan(FAR int *total, int scan, int warnings,
                            int old, int fresh, int pending)
{
  int shown_old;
  int shown_new;
  int deferred;
  int wait;

  if (!leak_scan(total, warnings) ||
      mm_kfence_leak_scan_stats(&shown_old, &shown_new,
                                &deferred, &wait) != 1)
    {
      return false;
    }

  printf("KFENCE LEAK FDEMO scan%d shown_pending=%d shown_new=%d "
         "deferred=%d max_pending_wait=%d\n",
         scan, shown_old, shown_new, deferred, wait);
  return shown_old == old && shown_new == fresh && deferred == pending &&
         (scan != 3 || wait >= 1);
}

/* Five fresh groups grow after seven older warnings were deferred.
 * Check that pending warnings get all five display slots first.
 */

static int kfence_leak_fdemo(void)
{
  FAR void *blocks[2 * FDEMO_SITES] =
  {
    NULL
  };

  FAR void **growth = blocks + FDEMO_SITES;
  int total = 0;
  bool ok;

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  ok = leak_gdemo_alloc(blocks, 0, FDEMO_SITES, 64) &&
       leak_fdemo_scan(&total, 1, 0, 0, 0, 0) && usleep(2200000) == 0 &&
       leak_gdemo_alloc(growth, 5, FDEMO_SITES, 256) &&
       leak_fdemo_scan(&total, 2, 12, 0, 5, 7) &&
       leak_gdemo_alloc(growth, 0, 5, 256) &&
       leak_fdemo_scan(&total, 3, 12, 5, 0, 7) &&
       leak_fdemo_scan(&total, 4, 7, 5, 0, 2) &&
       leak_fdemo_scan(&total, 5, 2, 2, 0, 0);
  ok = mm_kfence_leak_stop() == 0 && ok;
  leak_cleanup(blocks, 2 * FDEMO_SITES);
  return leak_verdict("FDEMO", total, 33, ok);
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

static int kfence_leak_sdemo(bool contrast)
{
  FAR void *stable[CACHE_SIZE] =
  {
    NULL
  };

  FAR void *backlog[SDEMO_BACKLOG] =
  {
    NULL
  };

  FAR void *warmup[CDEMO_WARMUP] =
  {
    NULL
  };

  int first = contrast ? 10 : 4;
  int second = contrast ? CDEMO_WARMUP : SDEMO_WARMUP;
  int last = contrast ? 5 : SDEMO_WARMUP / 2;
  int total = 0;
  bool ok = false;
  int scan;
  int i;

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; !contrast && i < CACHE_SIZE; i++)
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
          int limit = scan == 1 ? first : second;

          for (i = scan == 1 ? 0 : first; i < limit; i++)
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
          for (i = last; i < second; i++)
            {
              free(warmup[i]);
              warmup[i] = NULL;
            }
        }

      printf("KFENCE LEAK %s scan%d\n", contrast ? "CDEMO" : "SDEMO", scan);
      if (!leak_scan(&total, scan == 3 ? 1 : 0) ||
          (scan == 1 && usleep(2200000) != 0))
        {
          goto out;
        }
    }

  ok = true;

out:
  ok = mm_kfence_leak_stop() == 0 && ok;
  leak_cleanup(stable, CACHE_SIZE);
  leak_cleanup(backlog, SDEMO_BACKLOG);
  leak_cleanup(warmup, CDEMO_WARMUP);
  return leak_verdict(contrast ? "CDEMO" : "SDEMO", total, 1, ok);
}

#ifndef CONFIG_DISABLE_PTHREAD
static noinline_function FAR void *leak_calib_exit_alloc(int i)
{
  FAR void * volatile p = malloc(96 + i * 16);

  return p;
}

/* Start the worker before observation so its stack is excluded. The
 * caller owns all objects, including those left by an exited worker.
 */

static FAR void *leak_worker(FAR void *arg)
{
  FAR struct leak_worker_s *worker = arg;
  int i;

  for (; ; )
    {
      pthread_barrier_wait(&worker->barrier);
      if (worker->first < 0)
        {
          return NULL;
        }

      for (i = worker->first; i < worker->first + GROW_SIZE / 2; i++)
        {
          if (worker->calibration)
            {
              worker->blocks[i] = leak_calib_exit_alloc(i);
            }
          else
            {
              worker->blocks[i] = worker->fixed ?
                                  leak_sdemo_backlog_alloc() :
                                  leak_demo_leak_alloc(i);
            }
        }

      pthread_barrier_wait(&worker->barrier);
    }
}

static bool leak_worker_grow(FAR struct leak_worker_s *worker, int first)
{
  int i;

  worker->first = first;
  pthread_barrier_wait(&worker->barrier);
  pthread_barrier_wait(&worker->barrier);
  for (i = first; i < first + GROW_SIZE / 2; i++)
    {
      if (worker->blocks[i] == NULL ||
          !mm_kfence_is_tracked(worker->blocks[i]))
        {
          return false;
        }
    }

  return true;
}

static bool leak_worker_stop(FAR struct leak_worker_s *worker, pthread_t tid)
{
  worker->first = -1;
  pthread_barrier_wait(&worker->barrier);
  return pthread_join(tid, NULL) == 0;
}

/* Filter the same workload first by worker, then by caller. For the
 * threshold test, the worker exits after growing a fixed-size group.
 */

static bool leak_task_epochs(bool boundary, FAR int *total)
{
  FAR void *cache[CACHE_SIZE] =
  {
    NULL
  };

  struct leak_worker_s worker;
  pthread_t tid;
  bool joined = false;
  bool active = false;
  bool ok = false;
  int epoch;
  int filter;
  int i;

  memset(&worker, 0, sizeof(worker));
  worker.fixed = boundary;
  if (pthread_barrier_init(&worker.barrier, NULL, 2) != 0)
    {
      return false;
    }

  if (pthread_create(&tid, NULL, leak_worker, &worker) != 0)
    {
      pthread_barrier_destroy(&worker.barrier);
      return false;
    }

  for (epoch = 0; epoch < (boundary ? 1 : 2); epoch++)
    {
      filter = epoch == 0 ? (int)tid : (int)pthread_self();
      if (mm_kfence_leak_try_start(boundary ? -1 : filter) < 0)
        {
          goto out;
        }

      active = true;
      for (i = 0; i < CACHE_SIZE; i++)
        {
          cache[i] = leak_demo_cache_alloc();
          if (cache[i] == NULL || !mm_kfence_is_tracked(cache[i]))
            {
              goto out;
            }
        }

      if (!leak_worker_grow(&worker, 0) || !leak_scan(total, 0) ||
          (!boundary && usleep(2200000) != 0) ||
          !leak_worker_grow(&worker, GROW_SIZE / 2))
        {
          goto out;
        }

      if (boundary)
        {
          /* Count plus exit is exactly 60. Once the group ages, age
           * plus exit is 50. Neither exceeds the default threshold.
           */

          joined = true;
          if (!leak_worker_stop(&worker, tid) || !leak_scan(total, 0) ||
              usleep(2200000) != 0 || !leak_scan(total, 0))
            {
              goto out;
            }
        }
      else if (!leak_scan(total, epoch == 0 ? 1 : 0))
        {
          goto out;
        }

      active = false;
      if (mm_kfence_leak_stop() < 0)
        {
          goto out;
        }

      leak_cleanup(cache, CACHE_SIZE);
      leak_cleanup(worker.blocks, GROW_SIZE);
    }

  ok = true;

out:
  if (active)
    {
      mm_kfence_leak_stop();
    }

  if (!joined && !leak_worker_stop(&worker, tid))
    {
      ok = false;
    }

  pthread_barrier_destroy(&worker.barrier);
  leak_cleanup(cache, CACHE_SIZE);
  leak_cleanup(worker.blocks, GROW_SIZE);
  return ok;
}

/* Keep the two sites distinct even when their initial sizes agree. */

static noinline_function FAR void *leak_bdemo_flat(size_t size)
{
  FAR unsigned char *p = malloc(size);

  if (p != NULL)
    {
      p[0] = 0x61;
    }

  return p;
}

static noinline_function FAR void *leak_bdemo_rising(size_t size)
{
  FAR unsigned char *p = malloc(size);

  if (p != NULL)
    {
      p[0] = 0x62;
    }

  return p;
}

static bool leak_bdemo_means(FAR int *total)
{
  FAR void *blocks[8] =
  {
    NULL
  };

  bool ok = false;
  int i;

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return false;
    }

  /* Both groups start at 129 bytes for two objects. Only the second
   * group's mean rises when their totals become 258 and 259 bytes.
   */

  for (i = 0; i < 4; i++)
    {
      blocks[i] = leak_bdemo_flat(64 + (i & 1));
      blocks[4 + i] = leak_bdemo_rising(i == 0 ? 64 : 65);
      if (blocks[i] == NULL || !mm_kfence_is_tracked(blocks[i]) ||
          blocks[4 + i] == NULL || !mm_kfence_is_tracked(blocks[4 + i]))
        {
          goto out;
        }

      if (i == 1 && (!leak_scan(total, 0) || usleep(2200000) != 0))
        {
          goto out;
        }
    }

  ok = leak_scan(total, 1);

out:
  ok = mm_kfence_leak_stop() == 0 && ok;
  leak_cleanup(blocks, 8);
  return ok;
}

static int kfence_leak_task_demo(bool boundary)
{
  int total = 0;
  bool ok;

  ok = (!boundary || leak_bdemo_means(&total)) &&
       leak_task_epochs(boundary, &total);
  return leak_verdict(boundary ? "BDEMO" : "PDEMO", total, 1, ok);
}

/* Match the five workloads by the distinct count and byte total at each
 * scan. Populate the result from the scanner, rejecting missing or
 * ambiguous matches. Scores in the reference table are assertions only.
 */

static bool calib_read(FAR const struct calib_shape_s *shapes,
                       FAR struct calib_result_s *results, int scan)
{
  unsigned long long bytes;
  unsigned int count;
  unsigned int first;
  int score;
  int i;
  int j;

  for (i = 0; i < CALIB_SHAPES; i++)
    {
      results[i].score[scan] = -1;
    }

  for (j = 0; ; j++)
    {
      if (mm_kfence_leak_last_group(j, NULL, &count, &bytes, &score,
                                    NULL, &first) < 0)
        {
          break;
        }

      for (i = 0; i < CALIB_SHAPES; i++)
        {
          if (shapes[i].count[scan] == count &&
              shapes[i].bytes[scan] == bytes)
            {
              if (results[i].score[scan] >= 0)
                {
                  return false;
                }

              results[i].score[scan] = score;
              results[i].first = first;
            }
        }
    }

  for (i = 0; i < CALIB_SHAPES; i++)
    {
      if (results[i].score[scan] < 0)
        {
          return false;
        }
    }

  return true;
}

static bool calib_summary(FAR const struct calib_shape_s *shapes,
                          FAR const struct calib_result_s *results,
                          int total)
{
  int threshold = CONFIG_MM_KFENCE_LEAK_THRESHOLD;
  int legal = 0;
  int abnormal = INT_MAX;
  int peak;
  int i;
  int j;
  bool ok = true;

  for (i = 0; i < CALIB_SHAPES; i++)
    {
      peak = 0;
      for (j = 0; j < CALIB_SCANS; j++)
        {
          if (results[i].score[j] > peak)
            {
              peak = results[i].score[j];
            }

          if (results[i].score[j] != shapes[i].expected[j])
            {
              ok = false;
            }
        }

      if (results[i].first != shapes[i].first)
        {
          ok = false;
        }

      printf("KFENCE LEAK CALIB %-17s class=%s scan1=%d "
             "scan2=%d scan3=%d max=%d first_over_scan=%u\n",
             shapes[i].name, i < 2 ? "legal" : "abnormal",
             results[i].score[0], results[i].score[1], results[i].score[2],
             peak, results[i].first);
      if (i < 2 && peak > legal)
        {
          legal = peak;
        }
      else if (i >= 2 && peak < abnormal)
        {
          abnormal = peak;
        }
    }

  printf("KFENCE LEAK CALIB separation legal_max=%d threshold=%d "
         "abnormal_min_warn=%d warnings=%d expect_warnings=3\n",
         legal, threshold, abnormal, total);
  return ok && legal < threshold && threshold < abnormal;
}

/* Measure two legitimate workloads and three warning cases together.
 * Reuse distinct, non-inlined allocation sites. Create the worker before
 * observation and join it before scan two to exercise task exit.
 */

static int kfence_leak_calib(void)
{
  static const struct calib_shape_s shapes[CALIB_SHAPES] =
  {
    {
      "legal-cache",
      {
        8, 8, 8
      },
      {
        512, 512, 512
      },
      {
        0, 20, 20
      },
      0
    },
    {
      "warmup-fallback",
      {
        4, 16, 8
      },
      {
        192, 768, 384
      },
      {
        0, 50, 20
      },
      0
    },
    {
      "same-size-backlog",
      {
        10, 20, 30
      },
      {
        640, 1280, 1920
      },
      {
        0, 50, 70
      },
      3
    },
    {
      "varlen-backlog",
      {
        10, 20, 20
      },
      {
        2000, 5600, 5600
      },
      {
        0, 70, 20
      },
      2
    },
    {
      "task-exit",
      {
        10, 20, 20
      },
      {
        1680, 4960, 4960
      },
      {
        0, 100, 50
      },
      2
    }
  };

  FAR void *cache[CACHE_SIZE] =
  {
    NULL
  };

  FAR void *warmup[SDEMO_WARMUP] =
  {
    NULL
  };

  FAR void *backlog[SDEMO_BACKLOG] =
  {
    NULL
  };

  FAR void *varlen[GROW_SIZE] =
  {
    NULL
  };

  struct calib_result_s results[CALIB_SHAPES];
  struct leak_worker_s worker;
  pthread_t tid;
  bool active = false;
  bool joined = false;
  bool ok = false;
  int total = 0;
  int verbose = -1;
  int i;

  memset(&worker, 0, sizeof(worker));
  worker.calibration = true;
  if (pthread_barrier_init(&worker.barrier, NULL, 2) != 0)
    {
      return EXIT_FAILURE;
    }

  if (pthread_create(&tid, NULL, leak_worker, &worker) != 0)
    {
      pthread_barrier_destroy(&worker.barrier);
      return EXIT_FAILURE;
    }

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      goto out;
    }

  active = true;
  verbose = mm_kfence_leak_set_verbose(1);
  if (verbose < 0)
    {
      goto out;
    }

  for (i = 0; i < CACHE_SIZE; i++)
    {
      cache[i] = leak_demo_cache_alloc();
    }

  for (i = 0; i < 4; i++)
    {
      warmup[i] = leak_bdemo_flat(48);
    }

  for (i = 0; i < 10; i++)
    {
      backlog[i] = leak_sdemo_backlog_alloc();
      varlen[i] = leak_bdemo_rising(128 + 16 * i);
    }

  if (!leak_worker_grow(&worker, 0) || !leak_scan(&total, 0) ||
      !calib_read(shapes, results, 0) || usleep(2200000) != 0)
    {
      goto out;
    }

  for (i = 4; i < SDEMO_WARMUP; i++)
    {
      warmup[i] = leak_bdemo_flat(48);
    }

  for (i = 10; i < GROW_SIZE; i++)
    {
      backlog[i] = leak_sdemo_backlog_alloc();
      varlen[i] = leak_bdemo_rising(128 + 16 * i);
    }

  if (!leak_worker_grow(&worker, GROW_SIZE / 2))
    {
      goto out;
    }

  joined = true;
  if (!leak_worker_stop(&worker, tid) || !leak_scan(&total, 2) ||
      !calib_read(shapes, results, 1))
    {
      goto out;
    }

  for (i = 20; i < SDEMO_BACKLOG; i++)
    {
      backlog[i] = leak_sdemo_backlog_alloc();
    }

  leak_cleanup(warmup + 8, SDEMO_WARMUP - 8);
  ok = leak_scan(&total, 1) && calib_read(shapes, results, 2) &&
       calib_summary(shapes, results, total);

out:
  if (active)
    {
      ok = mm_kfence_leak_stop() == 0 && ok;
    }

  if (verbose >= 0)
    {
      ok = mm_kfence_leak_set_verbose(verbose) >= 0 && ok;
    }

  if (!joined)
    {
      leak_worker_stop(&worker, tid);
    }

  pthread_barrier_destroy(&worker.barrier);
  leak_cleanup(worker.blocks, GROW_SIZE);
  leak_cleanup(cache, CACHE_SIZE);
  leak_cleanup(warmup, SDEMO_WARMUP);
  leak_cleanup(backlog, SDEMO_BACKLOG);
  leak_cleanup(varlen, GROW_SIZE);
  return leak_verdict("CALIB", total, 3, ok);
}
#endif

/* Retain one site across the initial allocation and later backlog. */

static noinline_function FAR void *leak_rdemo_alloc(size_t size)
{
  FAR unsigned char *p = malloc(size);

  if (p != NULL)
    {
      p[0] = 0x52;
    }

  return p;
}

static int kfence_leak_rdemo(void)
{
  FAR unsigned char *blocks[21] =
  {
    NULL
  };

  FAR unsigned char *p;
  volatile size_t large = SIZE_MAX / 2;
  int total = 0;
  bool ok = false;
  int i;

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  if (mm_kfence_leak_set_verbose(1) < 0)
    {
      goto out;
    }

  for (i = 0; i < 10; i++)
    {
      blocks[i] = leak_rdemo_alloc(64);
      if (blocks[i] == NULL || !mm_kfence_is_tracked(blocks[i]))
        {
          goto out;
        }
    }

  if (!leak_scan(&total, 0) || usleep(2200000) != 0)
    {
      goto out;
    }

  for (i = 0; i < 10; i++)
    {
      size_t size = i < 8 ? 256 : 32;

      p = realloc(blocks[i], size);
      if (p == NULL)
        {
          goto out;
        }

      blocks[i] = p;
      if (!mm_kfence_is_tracked(p) || p[0] != 0x52 || malloc_size(p) != size)
        {
          goto out;
        }
    }

  /* A failed resize must keep both the bytes and the old identity. */

  p = realloc(blocks[0], large);
  if (p != NULL)
    {
      blocks[0] = p;
      goto out;
    }

  if (!mm_kfence_is_tracked(blocks[0]) || blocks[0][0] != 0x52 ||
      malloc_size(blocks[0]) != 256)
    {
      goto out;
    }

  free(blocks[9]);
  blocks[9] = NULL;
  if (!leak_scan(&total, 0))
    {
      goto out;
    }

  for (i = 10; i < 21; i++)
    {
      blocks[i] = leak_rdemo_alloc(256);
      if (blocks[i] == NULL || !mm_kfence_is_tracked(blocks[i]))
        {
          goto out;
        }
    }

  ok = leak_scan(&total, 1);

out:
  ok = mm_kfence_leak_stop() == 0 && ok;
  ok = mm_kfence_leak_set_verbose(0) >= 0 && ok;
  for (i = 0; i < 21; i++)
    {
      free(blocks[i]);
    }

  return leak_verdict("RDEMO", total, 1, ok);
}

/* Run synchronously with a finite count. An existing manual observation
 * must keep its baseline and filter.
 */

static int kfence_leak_auto(int count, int interval, int pid)
{
  int total = 0;
  int done;
  int ret;
  bool ok;

  ret = mm_kfence_leak_try_start(pid);
  if (ret < 0)
    {
      printf("KFENCE LEAK AUTO %s\n",
             ret == -EBUSY ? "REFUSED epoch already active" :
             "ABORT start failed");
      return EXIT_FAILURE;
    }

  for (done = 0; done < count; done++)
    {
      if (done > 0 && interval > 0 && usleep(interval * 1000) != 0)
        {
          break;
        }

      ret = mm_kfence_leak_scan();
      if (ret < 0)
        {
          break;
        }

      total += ret;
    }

  ok = mm_kfence_leak_stop() == 0 && done == count;
  printf("KFENCE LEAK AUTO DONE scans=%d/%d warnings=%d verdict=%s\n",
         done, count, total, ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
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

/* Use a volatile byte store to retain every pair in optimized builds.
 * Exclude observer start and stop from both timings.
 */

static long long offbench_churn(void)
{
  long long start;
  long long end;
  FAR unsigned char *p;
  int i;

  start = leak_bench_us();
  if (start < 0)
    {
      return -1;
    }

  for (i = 0; i < OFFBENCH_ITERS; i++)
    {
      p = malloc(64);
      if (p == NULL)
        {
          return -1;
        }

      *(FAR volatile unsigned char *)p = (unsigned char)i;
      free(p);
    }

  end = leak_bench_us();
  if (end <= start || end - start > UINT32_MAX)
    {
      return -1;
    }

  return end - start;
}

static long long offbench_median(FAR long long *samples)
{
  int i;
  int j;

  for (i = 1; i < OFFBENCH_RUNS; i++)
    {
      long long value = samples[i];

      for (j = i; j > 0 && samples[j - 1] > value; j--)
        {
          samples[j] = samples[j - 1];
        }

      samples[j] = value;
    }

  return samples[OFFBENCH_RUNS / 2];
}

static int kfence_leak_offbench(void)
{
  long long off[OFFBENCH_RUNS];
  long long on[OFFBENCH_RUNS];
  long long inactive;
  long long active;
  int i;

  if (CONFIG_MM_KFENCE_SAMPLE_N != 1 || mm_kfence_leak_is_active() != 0)
    {
      printf("KFENCE OFFBENCH requires full tracking and no session\n");
      return EXIT_FAILURE;
    }

  if (offbench_churn() < 0)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; i < OFFBENCH_RUNS; i++)
    {
      off[i] = offbench_churn();
      if (off[i] < 0 || mm_kfence_leak_try_start(-1) < 0)
        {
          return EXIT_FAILURE;
        }

      on[i] = offbench_churn();
      if (mm_kfence_leak_stop() < 0 || on[i] < 0)
        {
          return EXIT_FAILURE;
        }

      printf("KFENCE OFFBENCH round=%d off_us=%lu on_us=%lu iters=%d\n",
             i, (unsigned long)off[i], (unsigned long)on[i],
             OFFBENCH_ITERS);
    }

  inactive = offbench_median(off);
  active = offbench_median(on);
  printf("KFENCE OFFBENCH SUMMARY iters=%d off_median_ns_per_op=%ld "
         "on_median_ns_per_op=%ld delta_ns_per_op=%ld verdict=PASS\n",
         OFFBENCH_ITERS, (long)(inactive * 1000 / OFFBENCH_ITERS),
         (long)(active * 1000 / OFFBENCH_ITERS),
         (long)((active - inactive) * 1000 / OFFBENCH_ITERS));
  return EXIT_SUCCESS;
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

      if (mm_kfence_leak_scan() < 0)
        {
          return false;
        }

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
  if (mm_kfence_leak_try_start(-1) < 0)
    {
      free(blocks);
      return EXIT_FAILURE;
    }

  if (mm_kfence_leak_set_verbose(1) < 0 ||
      !leak_bench_scans("scan_empty"))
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
  complete = mm_kfence_leak_stop() == 0 && complete;
  complete = mm_kfence_leak_set_verbose(0) >= 0 && complete;
  leak_cleanup(blocks, BENCH_SITES * BENCH_PER_SITE);
  free(blocks);
  if (!complete)
    {
      printf("KFENCE LEAKBENCH ABORT (clock, allocation or tracking)\n");
      return EXIT_FAILURE;
    }

  for (i = 0; i < BENCH_PAIRS; i++)
    {
      start = leak_bench_us();
      if (mm_kfence_leak_try_start(-1) < 0 || mm_kfence_leak_stop() < 0)
        {
          return EXIT_FAILURE;
        }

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

#ifndef CONFIG_DISABLE_PTHREAD
static void all_item(FAR struct suite_s *suite, FAR const char *name, int rc)
{
  suite->total++;
  if (rc == EXIT_SUCCESS)
    {
      suite->passed++;
    }

  printf("KFENCE ALL item=%s rc=%d verdict=%s\n", name, rc,
         rc == EXIT_SUCCESS ? "PASS" : "FAIL");
}

/* Keep each command's own verdict.  Continue after a failure so that
 * the summary includes every test in the requested mode.
 */

static int kfence_all(bool quick)
{
  struct suite_s suite =
  {
    0
  };

  FAR const char *mode = quick ? "quick" : "full";
  int verbose;
  int rc;
  bool ok;

  if (!oom_config() || CONFIG_MM_KFENCE_MAX_TRACK != 1024)
    {
      printf("KFENCE ALL requires full tracking, 1024 slots "
             "and default quarantine limits\n");
      return EXIT_FAILURE;
    }

  if (mm_kfence_leak_is_active() != 0)
    {
      printf("KFENCE ALL REFUSED check for an active scan session\n");
      return EXIT_FAILURE;
    }

  verbose = mm_kfence_leak_set_verbose(0);
  if (verbose < 0)
    {
      return EXIT_FAILURE;
    }

  printf("KFENCE ALL BEGIN mode=%s\n", mode);
  all_item(&suite, "legal", kfence_legal());
  if (!quick)
    {
      all_item(&suite, "cases", kfence_cases());
    }

  all_item(&suite, "inject10", kfence_inject(10));
  if (!quick)
    {
      all_item(&suite, "phase", kfence_phase(10, 10000));
      all_item(&suite, "phase100", kfence_phase(100, 10000));
    }

  all_item(&suite, "leak-demo", kfence_leak_demo(false));
  if (!quick)
    {
      all_item(&suite, "leak-edemo", kfence_leak_demo(true));
      all_item(&suite, "leak-gdemo", kfence_leak_gdemo());
      all_item(&suite, "leak-fdemo", kfence_leak_fdemo());
      all_item(&suite, "leak-sdemo", kfence_leak_sdemo(false));
      all_item(&suite, "leak-pdemo", kfence_leak_task_demo(false));
      all_item(&suite, "leak-cdemo", kfence_leak_sdemo(true));
      all_item(&suite, "leak-bdemo", kfence_leak_task_demo(true));
      all_item(&suite, "leak-rdemo", kfence_leak_rdemo());
    }

  all_item(&suite, "leak-calib", kfence_leak_calib());
  if (!quick)
    {
      all_item(&suite, "leak-auto", kfence_leak_auto(3, 100, -1));
      all_item(&suite, "pressure", kfence_pressure());
      all_item(&suite, "conc", kfence_conc(CONC_TASKS));
      all_item(&suite, "conc12", kfence_conc(12));
      rc = kfence_leak_bench();
      printf("KFENCE ALL item=leak-bench verdict=INFO "
             "(not counted) rc=%d\n", rc);
      all_item(&suite, "leak-offbench", kfence_leak_offbench());
      all_item(&suite, "latency", kfence_latency());
    }

  all_item(&suite, "oom", kfence_oom());
  if (!quick)
    {
      all_item(&suite, "evict", kfence_evict());
    }

  all_item(&suite, "report", kfence_report());
  mm_kfence_stats();
  ok = suite.passed == suite.total;
  if (mm_kfence_leak_set_verbose(verbose) < 0)
    {
      printf("KFENCE ALL failed to restore scan logging\n");
      ok = false;
    }

  printf("KFENCE ALL SUMMARY mode=%s pass=%d/%d verdict=%s\n",
         mode, suite.passed, suite.total, ok ? "PASS" : "FAIL");
  printf("KFENCE ALL note: run ostest separately in NSH\n");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
#endif
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int count = 100;
  int n = 10;
  int blocks = 10000;
#ifndef CONFIG_DISABLE_PTHREAD
  int tasks = CONC_TASKS;
#endif
#ifdef CONFIG_MM_KFENCE_LEAK
  int interval = 500;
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

  if (argc >= 2 && argc <= 4 && strcmp(argv[1], "phase") == 0 &&
      (argc < 3 || parse_number(argv[2], 2, 1000, &n)) &&
      (argc < 4 || parse_number(argv[3], 100, 1000000, &blocks)))
    {
      return kfence_phase(n, blocks);
    }

  if (argc == 2 && strcmp(argv[1], "report") == 0)
    {
      return kfence_report();
    }

  if (argc == 2 && strcmp(argv[1], "pressure") == 0)
    {
      return kfence_pressure();
    }

  if (argc == 2 && strcmp(argv[1], "latency") == 0)
    {
      return kfence_latency();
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
  if ((argc == 2 || argc == 3) && strcmp(argv[1], "conc") == 0 &&
      (argc == 2 || parse_number(argv[2], 3, CONC_MAX, &tasks)))
    {
      return kfence_conc(tasks);
    }
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
  if (argc == 2 && strcmp(argv[1], "leak-bench") == 0)
    {
      return kfence_leak_bench();
    }

  if (argc == 2 && strcmp(argv[1], "leak-offbench") == 0)
    {
      return kfence_leak_offbench();
    }

  if (argc == 2 && strcmp(argv[1], "leak-fdemo") == 0)
    {
      return kfence_leak_fdemo();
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
      return kfence_leak_sdemo(false);
    }

  if (argc == 2 && strcmp(argv[1], "leak-cdemo") == 0)
    {
      return kfence_leak_sdemo(true);
    }

  if (argc == 2 && strcmp(argv[1], "leak-rdemo") == 0)
    {
      return kfence_leak_rdemo();
    }

  if (argc >= 2 && strcmp(argv[1], "leak-auto") == 0)
    {
      count = 3;
      if (argc > 5 ||
          (argc > 2 && !parse_number(argv[2], 1, 100, &count)) ||
          (argc > 3 && !parse_number(argv[3], 0, 60000, &interval)) ||
          (argc > 4 && !parse_number(argv[4], 0, INT_MAX, &pid)))
        {
          printf("Usage: kfence leak-auto [count] [interval_ms] [pid]\n");
          return EXIT_FAILURE;
        }

      return kfence_leak_auto(count, interval, pid);
    }

#ifndef CONFIG_DISABLE_PTHREAD
  if ((argc == 2 || (argc == 3 && strcmp(argv[2], "quick") == 0)) &&
      strcmp(argv[1], "all") == 0)
    {
      return kfence_all(argc == 3);
    }

  if (argc == 2 && strcmp(argv[1], "leak-calib") == 0)
    {
      return kfence_leak_calib();
    }

  if (argc == 2 && strcmp(argv[1], "leak-edemo") == 0)
    {
      return kfence_leak_demo(true);
    }

  if (argc == 2 && strcmp(argv[1], "leak-pdemo") == 0)
    {
      return kfence_leak_task_demo(false);
    }

  if (argc == 2 && strcmp(argv[1], "leak-bdemo") == 0)
    {
      return kfence_leak_task_demo(true);
    }
#endif

  if (argc >= 3 && strcmp(argv[1], "leak") == 0)
    {
      if (strcmp(argv[2], "start") == 0 &&
          (argc == 3 ||
           (argc == 4 && parse_number(argv[3], 0, INT_MAX, &pid))))
        {
          return mm_kfence_leak_start(pid) < 0 ? EXIT_FAILURE :
                 EXIT_SUCCESS;
        }

      if (argc == 3 && strcmp(argv[2], "scan") == 0)
        {
          return mm_kfence_leak_scan() < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
        }

      if (argc == 3 && strcmp(argv[2], "stop") == 0)
        {
          return mm_kfence_leak_stop() < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
        }

      if (argc == 3 && (strcmp(argv[2], "summary") == 0 ||
                        strcmp(argv[2], "verbose") == 0))
        {
          int verbose = strcmp(argv[2], "verbose") == 0;

          return mm_kfence_leak_set_verbose(verbose) < 0 ?
                 EXIT_FAILURE : EXIT_SUCCESS;
        }
    }
#endif

  printf("Usage: kfence stats | legal | cases | oom | evict | "
         "inject [1..%d]\n", INJECT_MAX);
  printf("       kfence report | pressure | latency | phase [n] [blocks]\n");
#ifndef CONFIG_DISABLE_PTHREAD
  printf("       kfence conc [tasks 3..%d]\n", CONC_MAX);
#endif
#ifdef CONFIG_MM_KFENCE_LEAK
  printf("       kfence leak start [pid] | leak scan | leak stop\n");
  printf("       kfence leak summary | leak verbose\n");
  printf("       kfence leak-auto [count] [interval_ms] [pid]\n");
  printf("       kfence leak-demo | leak-gdemo | leak-sdemo | leak-bench\n");
  printf("       kfence leak-cdemo | leak-rdemo | leak-fdemo\n");
  printf("       kfence leak-offbench\n");
#ifndef CONFIG_DISABLE_PTHREAD
  printf("       kfence leak-edemo | leak-pdemo | leak-bdemo\n");
  printf("       kfence leak-calib | all [quick]\n");
#endif
#endif
  return EXIT_FAILURE;
}
