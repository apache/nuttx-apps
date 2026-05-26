/****************************************************************************
 * apps/examples/jump_label/jump_label_main.c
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

#include <stdbool.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/clock.h>
#include <nuttx/jump_label.h>
#include <nuttx/percpu.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_ITERATIONS 1000
#define NSEC_PER_SEC    1000000000L

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct perf_result_s
{
  size_t elapsed_ns;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* API 1: DEFINE_STATIC_KEY_FALSE + static_branch_unlikely
 * Initial state: disabled (false). Branch body is the cold path.
 * Best practice pairing per jump_label.h.
 */

static DEFINE_STATIC_KEY_FALSE(g_false_key);
#define g_false_key REFERENCE_STATIC_KEY(g_false_key)

/* API 2: DEFINE_STATIC_KEY_TRUE + static_branch_likely
 * Initial state: enabled (true). Branch body is the hot path.
 * Best practice pairing per jump_label.h.
 */

static DEFINE_STATIC_KEY_TRUE(g_true_key);
#define g_true_key REFERENCE_STATIC_KEY(g_true_key)

/* API 3: DEFINE_STATIC_KEY_MAYBE + static_branch_maybe
 * Key type determined by Kconfig at compile time.
 * When CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED=y: TRUE key + likely
 * When CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED=n: FALSE key + unlikely
 */

static DEFINE_STATIC_KEY_MAYBE(CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED,
                               g_maybe_key);
#define g_maybe_key REFERENCE_STATIC_KEY(g_maybe_key)

/* Volatile counter to prevent compiler from optimizing away branches */

static volatile int g_side_effect;

/* Add inline and section if CONFIG_EXAMPLES_JUMP_LABEL_SECTION not empty */

#ifdef CONFIG_EXAMPLES_JUMP_LABEL_SECTION_REQUIRED
#define EXAMPLE_JUMP_LABEL_SECTION locate_code(CONFIG_EXAMPLES_JUMP_LABEL_SECTION) noinline_function
#else
#  define EXAMPLE_JUMP_LABEL_SECTION
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: perf_measure_ns
 *
 * Description:
 *   Convert perf_gettime delta to nanoseconds.
 *
 ****************************************************************************/

static size_t perf_measure_ns(clock_t start, clock_t end)
{
  struct timespec ts;

  perf_convert(end - start, &ts);
  return (size_t)(ts.tv_sec * NSEC_PER_SEC + ts.tv_nsec);
}

/****************************************************************************
 * Name: test_static_key_false
 *
 * Description:
 *   Demonstrate DEFINE_STATIC_KEY_FALSE + static_branch_unlikely.
 *
 *   Initial: key=false, branch NOT taken (NOP in jump_label path).
 *   After enable: key=true, branch IS taken (JMP patched in).
 *   After disable: key=false, branch NOT taken again.
 *
 ****************************************************************************/

EXAMPLE_JUMP_LABEL_SECTION
static void test_static_key_false(int iterations)
{
  clock_t start;
  clock_t end;
  size_t ns;
  int count;
  int i;

  printf("\n=== API 1: STATIC_KEY_FALSE +"
         " static_branch_unlikely ===\n");

  /* Phase 1: Initial state (false) — branch should NOT be taken */

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_unlikely(&g_false_key))
        {
          count++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [initial=false] taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         count, iterations, ns, ns / iterations);
  printf("  correctness: %s (expect 0 taken)\n",
         count == 0 ? "PASS" : "FAIL");

  /* Phase 2: Enable key — branch SHOULD be taken */

  static_key_enable(&g_false_key.key);

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_unlikely(&g_false_key))
        {
          count++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [enabled]      taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         count, iterations, ns, ns / iterations);
  printf("  correctness: %s (expect %d taken)\n",
         count == iterations ? "PASS" : "FAIL", iterations);

  /* Phase 3: Disable key — branch should NOT be taken again */

  static_key_disable(&g_false_key.key);

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_unlikely(&g_false_key))
        {
          count++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [disabled]     taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         count, iterations, ns, ns / iterations);
  printf("  correctness: %s (expect 0 taken)\n",
         count == 0 ? "PASS" : "FAIL");
}

/****************************************************************************
 * Name: test_static_key_true
 *
 * Description:
 *   Demonstrate DEFINE_STATIC_KEY_TRUE + static_branch_likely.
 *
 *   Initial: key=true, likely-branch IS taken (NOP in jump_label path).
 *   After disable: key=false, likely-branch NOT taken (JMP to else).
 *   After re-enable: key=true, likely-branch IS taken again.
 *
 ****************************************************************************/

EXAMPLE_JUMP_LABEL_SECTION
static void test_static_key_true(int iterations)
{
  clock_t start;
  clock_t end;
  size_t ns;
  int count;
  int i;

  printf("\n=== API 2: DEFINE_STATIC_KEY_TRUE + static_branch_likely ===\n");

  /* Phase 1: Initial state (true) — likely branch IS taken */

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_likely(&g_true_key))
        {
          count++;
        }
      else
        {
          g_side_effect++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [initial=true] taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         count, iterations, ns, ns / iterations);
  printf("  correctness: %s (expect %d taken)\n",
         count == iterations ? "PASS" : "FAIL", iterations);

  /* Phase 2: Disable key — likely branch should NOT be taken */

  static_key_disable(&g_true_key.key);

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_likely(&g_true_key))
        {
          count++;
        }
      else
        {
          g_side_effect++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [disabled]     taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         count, iterations, ns, ns / iterations);
  printf("  correctness: %s (expect 0 taken)\n",
         count == 0 ? "PASS" : "FAIL");

  /* Phase 3: Re-enable key — likely branch IS taken again */

  static_key_enable(&g_true_key.key);

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_likely(&g_true_key))
        {
          count++;
        }
      else
        {
          g_side_effect++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [re-enabled]   taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         count, iterations, ns, ns / iterations);
  printf("  correctness: %s (expect %d taken)\n",
         count == iterations ? "PASS" : "FAIL", iterations);
}

/****************************************************************************
 * Name: test_static_key_maybe
 *
 * Description:
 *   Demonstrate DEFINE_STATIC_KEY_MAYBE + static_branch_maybe.
 *
 *   Key type is determined at compile time by a Kconfig boolean:
 *     CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED=y → TRUE key + likely
 *     CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED=n → FALSE key + unlikely
 *
 *   This is useful when a feature's default on/off state is board-specific
 *   but can still be toggled at runtime.
 *
 ****************************************************************************/

EXAMPLE_JUMP_LABEL_SECTION
static void test_static_key_maybe(int iterations)
{
  clock_t start;
  clock_t end;
  size_t ns;
  int count;
  int i;
  bool initial = NX_IS_ENABLED(CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED);

  printf("\n=== API 3: DEFINE_STATIC_KEY_MAYBE + static_branch_maybe ===\n");
  printf("  compile-time CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED=%s\n",
         initial ? "y" : "n");

  /* Phase 1: Initial state — follows Kconfig */

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_maybe(CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED,
                              &g_maybe_key))
        {
          count++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [initial=%s]  taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         initial ? "true " : "false", count, iterations,
         ns, ns / iterations);
  printf("  correctness: %s (expect %d taken)\n",
         count == (initial ? iterations : 0) ? "PASS" : "FAIL",
         initial ? iterations : 0);

  /* Phase 2: Flip the key — opposite of initial */

  if (initial)
    {
      static_key_disable(&g_maybe_key.key);
    }
  else
    {
      static_key_enable(&g_maybe_key.key);
    }

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_maybe(CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED,
                              &g_maybe_key))
        {
          count++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [flipped=%s]  taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         initial ? "false" : "true ", count, iterations,
         ns, ns / iterations);
  printf("  correctness: %s (expect %d taken)\n",
         count == (initial ? 0 : iterations) ? "PASS" : "FAIL",
         initial ? 0 : iterations);

  /* Phase 3: Restore original state */

  if (initial)
    {
      static_key_enable(&g_maybe_key.key);
    }
  else
    {
      static_key_disable(&g_maybe_key.key);
    }

  count = 0;
  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_maybe(CONFIG_EXAMPLES_JUMP_LABEL_MAYBE_ENABLED,
                              &g_maybe_key))
        {
          count++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);

  printf("  [restored=%s] taken=%d/%d  total=%zuns  avg=%zuns/iter\n",
         initial ? "true " : "false", count, iterations,
         ns, ns / iterations);
  printf("  correctness: %s (expect %d taken)\n",
         count == (initial ? iterations : 0) ? "PASS" : "FAIL",
         initial ? iterations : 0);
}

/****************************************************************************
 * Name: test_perf_overhead
 *
 * Description:
 *   Measure perf_gettime overhead and compare branch costs:
 *   null-op, volatile bool, static_branch_unlikely, static_branch_likely.
 *
 ****************************************************************************/

EXAMPLE_JUMP_LABEL_SECTION
static void test_perf_overhead(int iterations)
{
  static volatile bool vol_false = false;
  clock_t start;
  clock_t end;
  size_t ns;
  int i;

  printf("\n=== Performance Comparison (avg ns/iter, %d iterations) ===\n",
         iterations);

  /* Baseline: perf_gettime overhead (empty measurement) */

  start = perf_gettime();
  end = perf_gettime();
  ns = perf_measure_ns(start, end);
  printf("  perf_gettime overhead:       %zuns\n", ns);

  /* Null-op loop */

  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      /* intentionally empty */
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);
  printf("  null-op loop:                %zuns total, %zuns/iter\n",
         ns, ns / iterations);

  /* Volatile bool (false) — compiler cannot optimize away */

  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (vol_false)
        {
          g_side_effect++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);
  printf("  volatile bool (false):       %zuns total, %zuns/iter\n",
         ns, ns / iterations);

  /* static_branch_unlikely (false key, not taken — NOP path) */

  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_unlikely(&g_false_key))
        {
          g_side_effect++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);
  printf("  static_branch_unlikely(F):   %zuns total, %zuns/iter\n",
         ns, ns / iterations);

  /* static_branch_likely (true key, taken — NOP path) */

  start = perf_gettime();
  for (i = 0; i < iterations; i++)
    {
      if (static_branch_likely(&g_true_key))
        {
          /* hot path — intentionally empty */
        }
      else
        {
          g_side_effect++;
        }
    }

  end = perf_gettime();
  ns = perf_measure_ns(start, end);
  printf("  static_branch_likely(T):     %zuns total, %zuns/iter\n",
         ns, ns / iterations);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 *
 * Description:
 *   jump_label example entry point.
 *   Demonstrates all three static key API variants with perf timing
 *   and correctness validation.
 *
 *   Usage: jump_label [-c iterations]
 *
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int iterations = TEST_ITERATIONS;
  int opt;

  while ((opt = getopt(argc, argv, "c:h")) != -1)
    {
      switch (opt)
        {
          case 'c':
            iterations = atoi(optarg);
            if (iterations <= 0)
              {
                iterations = TEST_ITERATIONS;
              }

            break;
          case 'h':
          default:
            printf("Usage: jump_label [-c iterations]\n");
            printf("  -c N   Number of iterations (default %d)\n",
                   TEST_ITERATIONS);
            return opt == 'h' ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }

  printf("Jump Label / Static Key Example\n");
  printf("================================\n");
  printf("Iterations: %d\n", iterations);
#ifdef CONFIG_ARCH_JUMP_LABEL
  printf("Backend: arch jump_label (binary patching)\n");
#else
  printf("Backend: fallback (volatile bool)\n");
#endif
#ifdef CONFIG_ARCH_JUMP_LABEL_PER_CPU
  printf("Per-CPU: enabled (cpu%d)\n", sched_getcpu());
#endif

  /* Run all three API demos */

  test_static_key_false(iterations);
  test_static_key_true(iterations);
  test_static_key_maybe(iterations);

  /* Performance comparison */

  test_perf_overhead(iterations);

  printf("\nDone.\n");
  return EXIT_SUCCESS;
}
