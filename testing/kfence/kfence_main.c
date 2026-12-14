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
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

#ifdef CONFIG_MM_KFENCE_LEAK
#  define GDEMO_SITES  129
#  define GDEMO_BLOCKS (3 * GDEMO_SITES)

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
  q = realloc(p, (size_t)256 * 1024 * 1024);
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

  if ((argc == 2 || argc == 3) && strcmp(argv[1], "inject") == 0 &&
      (argc == 2 || parse_number(argv[2], 1, INJECT_MAX, &count)))
    {
      return kfence_inject(count);
    }

#ifdef CONFIG_MM_KFENCE_LEAK
  if (argc == 2 && strcmp(argv[1], "leak-demo") == 0)
    {
      return kfence_leak_demo(false);
    }

  if (argc == 2 && strcmp(argv[1], "leak-gdemo") == 0)
    {
      return kfence_leak_gdemo();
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

  printf("Usage: kfence stats | legal | cases | inject [1..%d]\n",
         INJECT_MAX);
#ifdef CONFIG_MM_KFENCE_LEAK
  printf("       kfence leak start [pid] | leak scan | leak stop\n");
  printf("       kfence leak-demo | leak-gdemo\n");
#ifndef CONFIG_DISABLE_PTHREAD
  printf("       kfence leak-edemo\n");
#endif
#endif
  return EXIT_FAILURE;
}
