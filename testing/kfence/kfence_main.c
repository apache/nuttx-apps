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

#include "kfence_review.h"

static int kfence_help(void)
{
  int count = 0;

  printf("KFENCE HELP kfence <command> [args]\n");
  printf("KFENCE HELP exit 0 = PASS/INFO, 1 = FAIL/usage\n");
  printf("KFENCE HELP   help   this list\n");
  printf("KFENCE HELP   version kit + build info\n");
  printf("KFENCE HELP   bench  throughput phases A and B\n");
#ifdef CONFIG_MM_KFENCE
  printf("KFENCE HELP   perf [median|paired|breakdown]\n");
#else
  printf("KFENCE HELP   perf [median] unsaturated tier table\n");
#endif
  count += 4;
#ifdef CONFIG_MM_KFENCE
  printf("KFENCE HELP   diag   heap summary + detector counters\n");
  printf("KFENCE HELP   stats  counters + live objects\n");
  printf("KFENCE HELP   cases           basic regression checks\n");
  printf("KFENCE HELP   legal        legal paths 18/18\n");
  printf("KFENCE HELP   inject [n]   per-object attribution\n");
  printf("KFENCE HELP   report       offset exact vs region\n");
  printf("KFENCE HELP   fields       four-element field check\n");
  printf("KFENCE HELP   evict        canary check at eviction\n");
  printf("KFENCE HELP   oom          quarantine drain retry\n");
  printf("KFENCE HELP   pressure     table full + addr reuse\n");
  printf("KFENCE HELP   fuzz [seed] [ops]    legal allocation traffic\n");
  printf("KFENCE HELP   allocpath    calloc/strdup tracking\n");
  printf("KFENCE HELP   soak [s] [n] multi-task churn, 0 err\n");
  printf("KFENCE HELP   phase [n] [blocks]   sampling rotation\n");
  printf("KFENCE HELP   latency      malloc/free p50/p99/max\n");
  printf("KFENCE HELP   frag         fragmentation permille\n");
  count += 16;
#endif

#ifdef CONFIG_MM_KFENCE
#ifndef CONFIG_DISABLE_PTHREAD
  printf("KFENCE HELP   conc [n]     multi-task, deltas 1/1/1\n");
  count += 1;
#endif
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
  printf("KFENCE HELP   leak start [pid] | scan | stop | "
         "verbose | summary\n");
  printf("KFENCE HELP   leak-demo    stable 20 vs grow 70\n");
  printf("KFENCE HELP   leak-sdemo   sustained S vs warmup\n");
  printf("KFENCE HELP   leak-cdemo   release vs backlog\n");
  printf("KFENCE HELP   leak-rdemo   realloc inside epoch\n");
  printf("KFENCE HELP   leak-malign  memalign grouping\n");
  printf("KFENCE HELP   leak-gdemo   129 sites vs 128 cap\n");
  printf("KFENCE HELP   leak-fdemo   display fairness\n");
  printf("KFENCE HELP   leak-holdout untuned shapes, FP/miss\n");
  printf("KFENCE HELP   leak-trend   score series as CSV\n");
  printf("KFENCE HELP   leak-epoch   warn once per epoch\n");
  printf("KFENCE HELP   leak-big     >16KiB excluded, hint\n");
  printf("KFENCE HELP   leak-auto [count] [interval_ms] [pid]\n");
  printf("KFENCE HELP   leak-bench   INFO scan wall time\n");
  printf("KFENCE HELP   leak-scanbench summary vs verbose\n");
  printf("KFENCE HELP   leak-offbench observation on/off cost\n");
  count += 16;
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
#ifndef CONFIG_DISABLE_PTHREAD
  printf("KFENCE HELP   all [quick] [repeat [n]] [json]\n");
  printf("KFENCE HELP   leak-edemo   task exit holding: 100\n");
  printf("KFENCE HELP   leak-pdemo   pid-filtered epoch\n");
  printf("KFENCE HELP   leak-bdemo   score/age boundaries\n");
  printf("KFENCE HELP   leak-calib   legal 50 < 60 < warn 70\n");
  printf("KFENCE HELP   leak-eval [baseline]   scores and ablations\n");
  count += 6;
#endif
#endif

#ifdef CONFIG_MM_KFENCE
  printf("KFENCE HELP   legal-fail   resize ownership and cleanup\n");
  printf("KFENCE HELP   soak-long [rounds] [seconds]  cycle worker count\n");
  count += 2;
#ifdef CONFIG_MM_KFENCE_LEAK
  printf("KFENCE HELP   legal-matrix   12 workloads, five scans\n");
  printf("KFENCE HELP   branch-matrix  43 checks with positive controls\n");
  count += 2;
#endif
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
  printf("KFENCE HELP   leak-attr    match by representative block\n");
  printf("KFENCE HELP   leak-blind   labeled growth examples\n");
  printf("KFENCE HELP   scope        local ownership ledger\n");
  printf("KFENCE HELP   leak-follow  follow groups after a warning\n");
  printf("KFENCE HELP   blind2 [spec...|clear|add spec...|run]\n");
  count += 5;
  printf("KFENCE HELP   enhanced [cap counts]   live cache review\n");
  printf("KFENCE HELP   enhanced-demo   delayed ownership receipt\n");
  printf("KFENCE HELP   review run|long|life   follow-up evidence\n");
  count += 3;
#endif

  printf("KFENCE HELP DONE commands=%d verdict=INFO\n", count);
  return EXIT_SUCCESS;
}

static int kfence_version(void)
{
  printf("KFENCE VERSION kit=community arch=%s", CONFIG_ARCH);
#ifdef CONFIG_FRAME_POINTER
  printf(" frame_pointer=y");
#else
  printf(" frame_pointer=n");
#endif
#ifdef CONFIG_DEBUG_NOOPT
  printf(" optimize=noopt\n");
#elif defined(__OPTIMIZE__)
  printf(" optimize=optimized\n");
#else
  printf(" optimize=other\n");
#endif
#ifdef __VERSION__
  printf("KFENCE VERSION compiler=%s\n", __VERSION__);
#endif
#if defined(CONFIG_MM_KFENCE_LEAK) && !defined(CONFIG_DISABLE_PTHREAD)
  printf("KFENCE VERSION commands=55 kfence_all_items=36 quick_items=6\n");
#endif
  printf("KFENCE VERSION DONE verdict=INFO\n");
  return EXIT_SUCCESS;
}

static const size_t g_bench_sizes[] =
{
  16, 32, 48, 64, 96, 128, 256, 512
};

#define KFENCE_BENCH_NSIZES \
  (sizeof(g_bench_sizes) / sizeof(g_bench_sizes[0]))

static long long latency_ns(void)
{
  struct timespec ts;

  if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
    {
      return -1;
    }

  return (long long)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int lat_cmp(FAR const void *a, FAR const void *b)
{
  long long x = *(FAR const long long *)a;
  long long y = *(FAR const long long *)b;

  return (x > y) - (x < y);
}

#define KFENCE_PERF_ITERS   200000
#define KFENCE_PERF_LIVE    64
#define KFENCE_PERF_SAMPLES 10000

static FAR char *g_perf_ring[KFENCE_PERF_LIVE];

struct perf_snap_s
{
  unsigned int tracked;
  unsigned int dropped;
  unsigned int sampled_out;
  int sample_n;
  int groups_max;
  int enabled;
};

static void perf_snap(FAR struct perf_snap_s *s)
{
#ifdef CONFIG_MM_KFENCE
  s->enabled = mm_kfence_perf_stats(&s->tracked, &s->dropped,
                                    &s->sampled_out,
                                    &s->sample_n,
                                    &s->groups_max);
#else
  memset(s, 0, sizeof(*s));
#endif
}

static FAR const char *perf_tier(FAR struct perf_snap_s *s,
                                 FAR char *buf, size_t buflen)
{
  if (!s->enabled)
    {
      return "off";
    }

  if (s->sample_n < 0)
    {
      return "bypass";
    }

  if (s->sample_n <= 1)
    {
      return "full";
    }

  snprintf(buf, buflen, "sample%d", s->sample_n);
  return buf;
}

static int perf_ratio_ok(FAR struct perf_snap_s *s,
                         unsigned int tracked_delta, int ops)
{
  if (!s->enabled || s->sample_n < 0)
    {
      return tracked_delta == 0;
    }

  if (s->sample_n <= 1)
    {
      return tracked_delta >= (unsigned int)(ops * 99 / 100);
    }

  return tracked_delta >= (unsigned int)(ops / 2 / s->sample_n) &&
         tracked_delta <= (unsigned int)(2 * ops / s->sample_n + 10);
}

struct perf_round_s
{
  long long a_ops_per_sec;
  long long b_ops_per_sec;
  long long malloc_p50_ns;
  long long malloc_p99_ns;
  long long free_p50_ns;
  long long free_p99_ns;
};

static int perf_phase_iters(char phase, FAR struct perf_snap_s *base,
                            int iters, FAR long long *ops_out)
{
  struct perf_snap_s before;
  struct perf_snap_s after;
  char tierbuf[24];
  long long t0;
  long long elapsed_us;
  long long ops_per_sec;
  unsigned int tracked_delta;
  unsigned int dropped_delta;
  unsigned int sampled_delta;
  int fails = 0;
  int i;
  int ok;

  if (phase == 'B')
    {
      for (i = 0; i < KFENCE_PERF_LIVE; i++)
        {
          size_t n = g_bench_sizes[i % KFENCE_BENCH_NSIZES];

          g_perf_ring[i] = malloc(n);
          if (g_perf_ring[i] == NULL)
            {
              fails++;
            }
        }
    }

  perf_snap(&before);
  t0 = latency_ns();
  for (i = 0; i < iters; i++)
    {
      size_t n = g_bench_sizes[i % KFENCE_BENCH_NSIZES];

      if (phase == 'A')
        {
          FAR char *p = malloc(n);

          if (p == NULL)
            {
              fails++;
              continue;
            }

          p[0] = (char)i;
          p[n - 1] = (char)i;
          free(p);
        }
      else
        {
          int slot = i % KFENCE_PERF_LIVE;

          free(g_perf_ring[slot]);
          g_perf_ring[slot] = malloc(n);
          if (g_perf_ring[slot] == NULL)
            {
              fails++;
              continue;
            }

          g_perf_ring[slot][0] = (char)i;
          g_perf_ring[slot][n - 1] = (char)i;
        }
    }

  elapsed_us = (latency_ns() - t0) / 1000;
  perf_snap(&after);

  if (phase == 'B')
    {
      for (i = 0; i < KFENCE_PERF_LIVE; i++)
        {
          free(g_perf_ring[i]);
          g_perf_ring[i] = NULL;
        }
    }

  tracked_delta = after.tracked - before.tracked;
  dropped_delta = after.dropped - before.dropped;
  sampled_delta = after.sampled_out - before.sampled_out;
  ops_per_sec = elapsed_us > 0 ?
    (long long)iters * 1000000 / elapsed_us : 0;
  ok = fails == 0 && dropped_delta == 0 &&
       perf_ratio_ok(base, tracked_delta, iters);
  printf("KFENCE PERF tier=%s sample_n=%d phase=%c live=%d "
         "iters=%d elapsed_us=%lld ops_per_sec=%lld "
         "tracked_delta=%u dropped_delta=%u "
         "sampled_out_delta=%u registered_permille=%u "
         "alloc_fails=%d verdict=%s\n",
         perf_tier(base, tierbuf, sizeof(tierbuf)),
         base->sample_n, phase,
         phase == 'A' ? 1 : KFENCE_PERF_LIVE,
         iters, elapsed_us, ops_per_sec,
         tracked_delta, dropped_delta, sampled_delta,
         (unsigned int)((unsigned long long)tracked_delta *
                        1000 / (unsigned int)iters),
         fails, ok ? "PASS" : "FAIL");
  if (ops_out != NULL)
    {
      *ops_out = ops_per_sec;
    }

  return ok;
}

static int perf_phase(char phase, FAR struct perf_snap_s *base,
                      FAR long long *ops_out)
{
  return perf_phase_iters(phase, base, KFENCE_PERF_ITERS, ops_out);
}

static int perf_latency(FAR struct perf_snap_s *base,
                        FAR struct perf_round_s *round)
{
  struct perf_snap_s before;
  struct perf_snap_s after;
  char tierbuf[24];
  long long malloc_p50;
  long long malloc_p99;
  long long malloc_max;
  long long free_p50;
  long long free_p99;
  long long free_max;
  unsigned int tracked_delta;
  unsigned int dropped_delta;
  int fails = 0;
  int i;
  int ok;

  FAR long long *lat_samples;

  lat_samples = malloc(sizeof(long long) * KFENCE_PERF_SAMPLES);
  if (lat_samples == NULL)
    {
      printf("KFENCE PERF ABORT buffer alloc failed\n");
      return 0;
    }

  for (i = 0; i < KFENCE_PERF_LIVE; i++)
    {
      g_perf_ring[i] = malloc(64);
      if (g_perf_ring[i] == NULL)
        {
          fails++;
        }
    }

  perf_snap(&before);

  /* Malloc tail: free the slot untimed, time the replace.
   * Live count never exceeds KFENCE_PERF_LIVE.
   */

  for (i = 0; i < KFENCE_PERF_SAMPLES; i++)
    {
      int slot = i % KFENCE_PERF_LIVE;
      long long t0;

      free(g_perf_ring[slot]);
      t0 = latency_ns();
      g_perf_ring[slot] = malloc(64);
      lat_samples[i] = latency_ns() - t0;
      if (g_perf_ring[slot] == NULL)
        {
          fails++;
        }
    }

  qsort(lat_samples, KFENCE_PERF_SAMPLES,
        sizeof(long long), lat_cmp);
  malloc_p50 = lat_samples[KFENCE_PERF_SAMPLES / 2];
  malloc_p99 = lat_samples[(KFENCE_PERF_SAMPLES * 99) / 100];
  malloc_max = lat_samples[KFENCE_PERF_SAMPLES - 1];

  /* Free tail: time the free, replace untimed. */

  for (i = 0; i < KFENCE_PERF_SAMPLES; i++)
    {
      int slot = i % KFENCE_PERF_LIVE;
      long long t0 = latency_ns();

      free(g_perf_ring[slot]);
      lat_samples[i] = latency_ns() - t0;
      g_perf_ring[slot] = malloc(64);
      if (g_perf_ring[slot] == NULL)
        {
          fails++;
        }
    }

  qsort(lat_samples, KFENCE_PERF_SAMPLES,
        sizeof(long long), lat_cmp);
  free_p50 = lat_samples[KFENCE_PERF_SAMPLES / 2];
  free_p99 = lat_samples[(KFENCE_PERF_SAMPLES * 99) / 100];
  free_max = lat_samples[KFENCE_PERF_SAMPLES - 1];
  perf_snap(&after);

  for (i = 0; i < KFENCE_PERF_LIVE; i++)
    {
      free(g_perf_ring[i]);
      g_perf_ring[i] = NULL;
    }

  free(lat_samples);

  /* 2 * SAMPLES timed/untimed allocations in the window. */

  tracked_delta = after.tracked - before.tracked;
  dropped_delta = after.dropped - before.dropped;
  ok = fails == 0 && dropped_delta == 0 &&
       perf_ratio_ok(base, tracked_delta,
                     2 * KFENCE_PERF_SAMPLES);
  printf("KFENCE PERF tier=%s sample_n=%d latency live=%d "
         "samples=%d malloc_p50_ns=%lld malloc_p99_ns=%lld "
         "malloc_max_ns=%lld free_p50_ns=%lld "
         "free_p99_ns=%lld free_max_ns=%lld "
         "tracked_delta=%u dropped_delta=%u "
         "alloc_fails=%d verdict=%s\n",
         perf_tier(base, tierbuf, sizeof(tierbuf)),
         base->sample_n, KFENCE_PERF_LIVE,
         KFENCE_PERF_SAMPLES,
         malloc_p50, malloc_p99, malloc_max,
         free_p50, free_p99, free_max,
         tracked_delta, dropped_delta, fails,
         ok ? "PASS" : "FAIL");
  if (round != NULL)
    {
      round->malloc_p50_ns = malloc_p50;
      round->malloc_p99_ns = malloc_p99;
      round->free_p50_ns = free_p50;
      round->free_p99_ns = free_p99;
    }

  return ok;
}

static int kfence_perf_round(FAR struct perf_snap_s *base,
                             int round, int rounds,
                             FAR struct perf_round_s *result)
{
  char tierbuf[24];
  int i;
  int ok = 1;

  printf("KFENCE PERF BEGIN tier=%s sample_n=%d "
         "groups_max=%d live_max=%d iters=%d round=%d/%d "
         "(unsaturated: dropped_delta must stay 0)\n",
         perf_tier(base, tierbuf, sizeof(tierbuf)),
         base->sample_n, base->groups_max, KFENCE_PERF_LIVE,
         KFENCE_PERF_ITERS, round, rounds);

  /* Warm-up: quarantine/table steady state, outside every
   * measured window.
   */

  for (i = 0; i < 2000; i++)
    {
      FAR char *p = malloc(64);

      if (p != NULL)
        {
          free(p);
        }
    }

  memset(result, 0, sizeof(*result));
  ok = perf_phase('A', base, &result->a_ops_per_sec) && ok;
  ok = perf_phase('B', base, &result->b_ops_per_sec) && ok;
  ok = perf_latency(base, result) && ok;
  printf("KFENCE PERF SUMMARY tier=%s round=%d/%d verdict=%s\n",
         perf_tier(base, tierbuf, sizeof(tierbuf)),
         round, rounds, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

static int kfence_bench(void)
{
  struct perf_snap_s base;
  long long rate;
  int ok;

  perf_snap(&base);
  ok = perf_phase('A', &base, &rate);
  ok = perf_phase('B', &base, &rate) && ok;
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int kfence_perf(void)
{
  struct perf_snap_s base;
  struct perf_round_s result;

  perf_snap(&base);
  return kfence_perf_round(&base, 1, 1, &result);
}

#define KFENCE_PERF_MEDIAN_ROUNDS 3

static long long perf_median3(long long a, long long b, long long c)
{
  long long v[3];
  int i;
  int j;

  v[0] = a;
  v[1] = b;
  v[2] = c;
  for (i = 0; i < 3; i++)
    {
      for (j = i + 1; j < 3; j++)
        {
          if (v[j] < v[i])
            {
              long long t = v[i];

              v[i] = v[j];
              v[j] = t;
            }
        }
    }

  return v[1];
}

static int kfence_perf_median(void)
{
  struct perf_snap_s base;
  struct perf_round_s r[KFENCE_PERF_MEDIAN_ROUNDS];
  char tierbuf[24];
  int i;
  int ok = 1;

  perf_snap(&base);
  for (i = 0; i < KFENCE_PERF_MEDIAN_ROUNDS; i++)
    {
      if (kfence_perf_round(&base, i + 1,
                            KFENCE_PERF_MEDIAN_ROUNDS,
                            &r[i]) != 0)
        {
          ok = 0;
        }
    }

  printf("KFENCE PERF MEDIAN tier=%s sample_n=%d rounds=%d "
         "phaseA_ops_per_sec_median=%lld "
         "phaseB_ops_per_sec_median=%lld "
         "malloc_p50_ns_median=%lld "
         "malloc_p99_ns_median=%lld "
         "free_p50_ns_median=%lld "
         "free_p99_ns_median=%lld verdict=%s\n",
         perf_tier(&base, tierbuf, sizeof(tierbuf)),
         base.sample_n, KFENCE_PERF_MEDIAN_ROUNDS,
         perf_median3(r[0].a_ops_per_sec, r[1].a_ops_per_sec,
                      r[2].a_ops_per_sec),
         perf_median3(r[0].b_ops_per_sec, r[1].b_ops_per_sec,
                      r[2].b_ops_per_sec),
         perf_median3(r[0].malloc_p50_ns, r[1].malloc_p50_ns,
                      r[2].malloc_p50_ns),
         perf_median3(r[0].malloc_p99_ns, r[1].malloc_p99_ns,
                      r[2].malloc_p99_ns),
         perf_median3(r[0].free_p50_ns, r[1].free_p50_ns,
                      r[2].free_p50_ns),
         perf_median3(r[0].free_p99_ns, r[1].free_p99_ns,
                      r[2].free_p99_ns),
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#ifdef CONFIG_MM_KFENCE
#define KFENCE_PERF_PAIRS       10
#define KFENCE_PERF_PAIR_ITERS  50000
#define KFENCE_PERF_WARMUP      5000
#define KFENCE_PERF_PROBE_ITERS 200000
#define KFENCE_PERF_BT_ITERS    50000

static void perf_warmup(void)
{
  int i;

  for (i = 0; i < KFENCE_PERF_WARMUP; i++)
    {
      FAR volatile char *p = malloc(64);

      if (p != NULL)
        {
          *p = 1;
          free((FAR void *)p);
        }
    }
}

static void perf_sort10(FAR long long *v, int n)
{
  int i;
  int j;

  for (i = 0; i < n; i++)
    {
      for (j = i + 1; j < n; j++)
        {
          if (v[j] < v[i])
            {
              long long t = v[i];

              v[i] = v[j];
              v[j] = t;
            }
        }
    }
}

/* The ten differences use the mean of the middle values. For each
 * five-block drift window use the middle value of that window.
 */

static long long perf_sorted_median(FAR long long *sorted, int n)
{
  if (n % 2 != 0)
    {
      return sorted[n / 2];
    }

  return (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
}

static int perf_paired_block(int sample_n, FAR long long *a_ops,
                             FAR long long *b_ops)
{
  struct perf_snap_s base;
  int ok = 1;

  *a_ops = 0;
  *b_ops = 0;
  mm_kfence_perf_set_sample_override(sample_n);
  perf_snap(&base);
  perf_warmup();
  ok = perf_phase_iters('A', &base, KFENCE_PERF_PAIR_ITERS,
                        a_ops) && ok;
  ok = perf_phase_iters('B', &base, KFENCE_PERF_PAIR_ITERS,
                        b_ops) && ok;
  return ok;
}

/* Reverse order on each pair. A bypass block still executes the hooks. */

static int kfence_perf_paired(void)
{
  struct perf_snap_s base;
  long long off_a[KFENCE_PERF_PAIRS];
  long long off_b[KFENCE_PERF_PAIRS];
  long long sam_a[KFENCE_PERF_PAIRS];
  long long sam_b[KFENCE_PERF_PAIRS];
  long long ovh_a[KFENCE_PERF_PAIRS];
  long long ovh_b[KFENCE_PERF_PAIRS];
  long long sorted[KFENCE_PERF_PAIRS];
  long long drift_a;
  long long drift_b;
  int i;
  int ok = 1;

  perf_snap(&base);
  if (!base.enabled)
    {
      printf("KFENCE PERF PAIRED ABORT detector disabled "
             "(paired needs an enabled build) verdict=FAIL\n");
      return 1;
    }

  printf("KFENCE PERF PAIRED BEGIN pairs=%d iters=%d "
         "warmup=%d tiers=bypass,sample1000 order=AB/BA "
         "note=bypass-relative-not-compile-off\n",
         KFENCE_PERF_PAIRS, KFENCE_PERF_PAIR_ITERS,
         KFENCE_PERF_WARMUP);

  for (i = 0; i < KFENCE_PERF_PAIRS; i++)
    {
      if (i % 2 == 0)
        {
          ok = perf_paired_block(-1, &off_a[i], &off_b[i]) && ok;
          ok = perf_paired_block(1000, &sam_a[i],
                                 &sam_b[i]) && ok;
        }
      else
        {
          ok = perf_paired_block(1000, &sam_a[i],
                                 &sam_b[i]) && ok;
          ok = perf_paired_block(-1, &off_a[i], &off_b[i]) && ok;
        }

      ovh_a[i] = off_a[i] > 0 ?
        (off_a[i] - sam_a[i]) * 1000 / off_a[i] : 0;
      ovh_b[i] = off_b[i] > 0 ?
        (off_b[i] - sam_b[i]) * 1000 / off_b[i] : 0;
      printf("KFENCE PERF PAIR pair=%d/%d order=%s "
             "bypassA_ops=%lld sampleA_ops=%lld "
             "overheadA_permille=%lld bypassB_ops=%lld "
             "sampleB_ops=%lld overheadB_permille=%lld\n",
             i + 1, KFENCE_PERF_PAIRS,
             i % 2 == 0 ? "AB" : "BA",
             off_a[i], sam_a[i], ovh_a[i],
             off_b[i], sam_b[i], ovh_b[i]);
    }

  mm_kfence_perf_set_sample_override(0);
  perf_snap(&base);

  memcpy(sorted, off_a, sizeof(sorted));
  perf_sort10(sorted, KFENCE_PERF_PAIRS / 2);
  drift_a = perf_sorted_median(sorted, KFENCE_PERF_PAIRS / 2);
  memcpy(sorted, &off_a[KFENCE_PERF_PAIRS / 2],
         sizeof(sorted) / 2);
  perf_sort10(sorted, KFENCE_PERF_PAIRS / 2);
  drift_a = drift_a > 0 ?
    (perf_sorted_median(sorted, KFENCE_PERF_PAIRS / 2) -
     drift_a) * 1000 / drift_a : 0;
  memcpy(sorted, off_b, sizeof(sorted));
  perf_sort10(sorted, KFENCE_PERF_PAIRS / 2);
  drift_b = perf_sorted_median(sorted, KFENCE_PERF_PAIRS / 2);
  memcpy(sorted, &off_b[KFENCE_PERF_PAIRS / 2],
         sizeof(sorted) / 2);
  perf_sort10(sorted, KFENCE_PERF_PAIRS / 2);
  drift_b = drift_b > 0 ?
    (perf_sorted_median(sorted, KFENCE_PERF_PAIRS / 2) -
     drift_b) * 1000 / drift_b : 0;

  memcpy(sorted, ovh_a, sizeof(sorted));
  perf_sort10(sorted, KFENCE_PERF_PAIRS);
  printf("KFENCE PERF PAIRED phase=A pairs=%d "
         "overhead_permille_median=%lld q1=%lld q3=%lld "
         "min=%lld max=%lld bypass_drift_permille=%lld\n",
         KFENCE_PERF_PAIRS,
         perf_sorted_median(sorted, KFENCE_PERF_PAIRS),
         sorted[2], sorted[7], sorted[0],
         sorted[KFENCE_PERF_PAIRS - 1], drift_a);
  memcpy(sorted, ovh_b, sizeof(sorted));
  perf_sort10(sorted, KFENCE_PERF_PAIRS);
  printf("KFENCE PERF PAIRED phase=B pairs=%d "
         "overhead_permille_median=%lld q1=%lld q3=%lld "
         "min=%lld max=%lld bypass_drift_permille=%lld\n",
         KFENCE_PERF_PAIRS,
         perf_sorted_median(sorted, KFENCE_PERF_PAIRS),
         sorted[2], sorted[7], sorted[0],
         sorted[KFENCE_PERF_PAIRS - 1], drift_b);
  printf("KFENCE PERF PAIRED SUMMARY restored_sample_n=%d "
         "verdict=%s\n",
         base.sample_n, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

static long long perf_churn_ns_per_op(int sample_n, FAR int *ok_io)
{
  struct perf_snap_s base;
  long long ops = 0;

  mm_kfence_perf_set_sample_override(sample_n);
  perf_snap(&base);
  perf_warmup();
  *ok_io = perf_phase_iters('A', &base,
                            KFENCE_PERF_PAIR_ITERS,
                            &ops) && *ok_io;
  return ops > 0 ? 1000000000LL / ops : 0;
}

/* Times are observations. Only the probe counts determine the verdict. */

static int kfence_perf_breakdown(void)
{
  struct perf_snap_s base;
  long long t0;
  long long decide_ns;
  long long offset_ns;
  long long bypass_ns;
  long long probe_ns;
  long long counter_ns;
  long long bt_ns = -1;
  long long churn_bypass[3];
  long long churn_full[3];
  long long churn_sam[3];
  unsigned int checksum = 0;
  int hits = 0;
  int absent = 0;
  int counter_sum = 0;
  int frames = 0;
  int i;
  int ok = 1;

  perf_snap(&base);
  if (!base.enabled)
    {
      printf("KFENCE PERF BREAKDOWN ABORT detector disabled "
             "verdict=FAIL\n");
      return 1;
    }

  printf("KFENCE PERF BREAKDOWN BEGIN probe_iters=%d "
         "bt_iters=%d churn_iters=%d\n",
         KFENCE_PERF_PROBE_ITERS, KFENCE_PERF_BT_ITERS,
         KFENCE_PERF_PAIR_ITERS);

  mm_kfence_perf_set_sample_override(1000);
  t0 = latency_ns();
  for (i = 0; i < KFENCE_PERF_PROBE_ITERS; i++)
    {
      hits += mm_kfence_perf_decide_once();
    }

  decide_ns = (latency_ns() - t0) / KFENCE_PERF_PROBE_ITERS;
  ok = hits >= KFENCE_PERF_PROBE_ITERS / 2000 &&
       hits <= KFENCE_PERF_PROBE_ITERS / 500 + 10 && ok;

  t0 = latency_ns();
  for (i = 0; i < KFENCE_PERF_PROBE_ITERS; i++)
    {
      checksum += mm_kfence_sample_offset(
                    (unsigned int)(i / 1000), 1000);
    }

  offset_ns = (latency_ns() - t0) / KFENCE_PERF_PROBE_ITERS;

  mm_kfence_perf_set_sample_override(-1);
  t0 = latency_ns();
  for (i = 0; i < KFENCE_PERF_PROBE_ITERS; i++)
    {
      hits += mm_kfence_perf_decide_once();
    }

  bypass_ns = (latency_ns() - t0) / KFENCE_PERF_PROBE_ITERS;

  {
    FAR char *blocks[64];
    int nb = 0;

    for (i = 0; i < 64; i++)
      {
        blocks[i] = malloc(64);
        if (blocks[i] != NULL)
          {
            nb++;
          }
      }

    ok = nb == 64 && ok;
    t0 = latency_ns();
    for (i = 0; i < KFENCE_PERF_PROBE_ITERS; i++)
      {
        absent += mm_kfence_perf_probe_absent_once(
                    blocks[i & 63]);
      }

    probe_ns = (latency_ns() - t0) / KFENCE_PERF_PROBE_ITERS;
    ok = absent == KFENCE_PERF_PROBE_ITERS && ok;

    t0 = latency_ns();
    for (i = 0; i < KFENCE_PERF_PROBE_ITERS; i++)
      {
        counter_sum += mm_kfence_perf_counter_once();
      }

    counter_ns = (latency_ns() - t0) / KFENCE_PERF_PROBE_ITERS;
    ok = counter_sum == KFENCE_PERF_PROBE_ITERS && ok;

    for (i = 0; i < 64; i++)
      {
        free(blocks[i]);
      }
  }

  if (mm_kfence_perf_capture_bt_once() >= 0)
    {
      t0 = latency_ns();
      for (i = 0; i < KFENCE_PERF_BT_ITERS; i++)
        {
          frames += mm_kfence_perf_capture_bt_once();
        }

      bt_ns = (latency_ns() - t0) / KFENCE_PERF_BT_ITERS;
      ok = frames > 0 && ok;
    }

  for (i = 0; i < 3; i++)
    {
      churn_bypass[i] = perf_churn_ns_per_op(-1, &ok);
      churn_full[i] = perf_churn_ns_per_op(1, &ok);
      churn_sam[i] = perf_churn_ns_per_op(1000, &ok);
    }

  mm_kfence_perf_set_sample_override(0);
  perf_snap(&base);
  printf("KFENCE PERF BREAKDOWN decide1000_ns=%lld "
         "decide_hits=%d offset_ns=%lld bypass_decide_ns=%lld "
         "capture_bt_ns=%lld capture_frames_avg=%d "
         "checksum=%u\n",
         decide_ns, hits, offset_ns, bypass_ns, bt_ns,
         bt_ns >= 0 ? frames / KFENCE_PERF_BT_ITERS : -1,
         checksum);
  printf("KFENCE PERF BREAKDOWN fastpath "
         "probe_absent_ns=%lld probe_absent_hits=%d "
         "atomic_counter_ns=%lld counter_checksum=%d "
         "note=untracked_pair_pays_decide+counter+2xprobe\n",
         probe_ns, absent, counter_ns, counter_sum);
  printf("KFENCE PERF BREAKDOWN churn_ns_per_op "
         "bypass=%lld full=%lld sample1000=%lld "
         "registration_ns_per_tracked=%lld "
         "amortized1000_ns=%lld\n",
         perf_median3(churn_bypass[0], churn_bypass[1],
                      churn_bypass[2]),
         perf_median3(churn_full[0], churn_full[1],
                      churn_full[2]),
         perf_median3(churn_sam[0], churn_sam[1],
                      churn_sam[2]),
         perf_median3(churn_full[0], churn_full[1],
                      churn_full[2]) -
         perf_median3(churn_bypass[0], churn_bypass[1],
                      churn_bypass[2]),
         perf_median3(churn_sam[0], churn_sam[1],
                      churn_sam[2]) -
         perf_median3(churn_bypass[0], churn_bypass[1],
                      churn_bypass[2]));
  printf("KFENCE PERF BREAKDOWN SUMMARY restored_sample_n=%d "
         "verdict=%s\n",
         base.sample_n, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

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

#define KFENCE_FIELDS_RPT_OVERFLOW    1
#define KFENCE_FIELDS_RPT_UAF         2
#define KFENCE_FIELDS_RPT_DOUBLEFREE  3

static int fields_check(FAR const char *name, int expect_type,
                        FAR void *expect_mem,
                        unsigned long long expect_size,
                        long long expect_offset,
                        int expect_kind)
{
  struct mm_kfence_last_s r;
  int me = (int)getpid();
  int ok;

  if (mm_kfence_report_last(&r) != 1)
    {
      return 0;
    }

  ok = r.seq > 0 && r.type == expect_type &&
       r.mem == expect_mem && r.size == expect_size &&
       r.alloc_pid == me && r.free_pid == me && r.detect_pid == me &&
       strcmp(r.alloc_comm, "kfence") == 0 &&
       strcmp(r.free_comm, "kfence") == 0 &&
       strcmp(r.detect_comm, "kfence") == 0 &&
       r.bt_frames > 0 && r.bt_truncated == (r.bt_frames >= 8);
  if (expect_offset >= 0)
    {
      ok = ok && r.offset == (size_t)expect_offset &&
           r.offset_kind == expect_kind;
    }

  printf("KFENCE FIELDS %s type=%d addr=%p size=%zu "
         "offset=%zu kind=%s alloc_pid=%d free_pid=%d "
         "detect_pid=%d bt_frames=%d bt_truncated=%d "
         "verdict=%s\n",
         name, r.type, r.mem, r.size, r.offset,
         r.offset_kind == MM_KFENCE_OFFSET_REGION ? "region" : "exact",
         r.alloc_pid, r.free_pid, r.detect_pid, r.bt_frames,
         r.bt_truncated, ok ? "PASS" : "FAIL");
  return ok;
}

static int fields_evict_until(FAR void *victim, unsigned int since_seq)
{
  int i;

  for (i = 0; i < 160; i++)
    {
      FAR unsigned char *p = malloc(EVICT_SIZE);

      if (p == NULL)
        {
          return 0;
        }

      memset(p, 0x30 + (i & 0x1f), EVICT_SIZE);
      free(p);
      if (mm_kfence_report_match(victim,
                                 KFENCE_FIELDS_RPT_UAF,
                                 since_seq) == 1)
        {
          return 1;
        }
    }

  return 0;
}

static int kfence_fields(void)
{
  unsigned int ov0;
  unsigned int uaf0;
  unsigned int df0;
  unsigned int ov1;
  unsigned int uaf1;
  unsigned int df1;
  unsigned int seq0;
  FAR unsigned char *p;
  volatile uintptr_t addr;
  int ok = 1;
  int verdict;

  if (!mm_kfence_counters(NULL, &ov0, &uaf0, &df0))
    {
      printf("KFENCE FIELDS SUMMARY verdict=SKIP "
             "(detector disabled)\n");
      return 1;
    }

  /* Overflow: canary byte at offset 32, reported at free. */

  p = malloc(32);
  if (p == NULL || !mm_kfence_is_tracked(p))
    {
      printf("KFENCE FIELDS SUMMARY verdict=%s (%s)\n",
             p == NULL ? "FAIL" : "SKIP",
             p == NULL ? "alloc fail" : "sampled out");
      free(p);
      return 1;
    }

  memset(p, 0x41, 32);
  addr = (uintptr_t)p;
  test_write((FAR unsigned char *)addr, 32);
  free(p);
  ok = fields_check("overflow", KFENCE_FIELDS_RPT_OVERFLOW,
                    (void *)addr,
                    32, 32, MM_KFENCE_OFFSET_EXACT) && ok;

  /* UAF exact: dangling write inside the fingerprint shadow. */

  p = malloc(REPORT_SIZE);
  if (p == NULL || !mm_kfence_is_tracked(p))
    {
      printf("KFENCE FIELDS SUMMARY verdict=%s (%s)\n",
             p == NULL ? "FAIL" : "SKIP",
             p == NULL ? "alloc fail" : "sampled out");
      free(p);
      return 1;
    }

  memset(p, 0x42, REPORT_SIZE);
  addr = (uintptr_t)p;
  seq0 = mm_kfence_report_seq();
  free(p);
  test_write((FAR unsigned char *)addr, 10);
  ok = fields_evict_until((void *)addr, seq0) && ok;
  ok = fields_check("uaf-exact", KFENCE_FIELDS_RPT_UAF,
                    (void *)addr,
                    REPORT_SIZE, 10,
                    MM_KFENCE_OFFSET_EXACT) && ok;

  /* UAF region: dangling write beyond the 128-byte shadow. */

  p = malloc(REPORT_SIZE);
  if (p == NULL || !mm_kfence_is_tracked(p))
    {
      printf("KFENCE FIELDS SUMMARY verdict=%s (%s)\n",
             p == NULL ? "FAIL" : "SKIP",
             p == NULL ? "alloc fail" : "sampled out");
      free(p);
      return 1;
    }

  memset(p, 0x43, REPORT_SIZE);
  addr = (uintptr_t)p;
  seq0 = mm_kfence_report_seq();
  free(p);
  test_write((FAR unsigned char *)addr, 300);
  ok = fields_evict_until((void *)addr, seq0) && ok;
  ok = fields_check("uaf-region", KFENCE_FIELDS_RPT_UAF,
                    (void *)addr,
                    REPORT_SIZE, 128,
                    MM_KFENCE_OFFSET_REGION) && ok;

  /* Double free: second free of a quarantined block, swallowed
   * and reported; never loop this (the block leaves quarantine
   * on eviction and a later free would be a real heap free).
   */

  p = malloc(64);
  if (p == NULL || !mm_kfence_is_tracked(p))
    {
      printf("KFENCE FIELDS SUMMARY verdict=%s (%s)\n",
             p == NULL ? "FAIL" : "SKIP",
             p == NULL ? "alloc fail" : "sampled out");
      free(p);
      return 1;
    }

  memset(p, 0x44, 64);
  addr = (uintptr_t)p;
  free(p);
  test_release((FAR void *)addr);
  ok = fields_check("doublefree", KFENCE_FIELDS_RPT_DOUBLEFREE,
                    (void *)addr, 64, -1,
                    MM_KFENCE_OFFSET_EXACT) && ok;

  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
  verdict = ok && ov1 - ov0 == 1 && uaf1 - uaf0 == 2 &&
            df1 - df0 == 1;
  printf("KFENCE FIELDS SUMMARY overflow_delta=%u "
         "uaf_delta=%u doublefree_delta=%u verdict=%s\n",
         ov1 - ov0, uaf1 - uaf0, df1 - df0,
         verdict ? "PASS" : "FAIL");
  return verdict ? 0 : 1;
}

static int conc_check(FAR const char *p, size_t n, unsigned char pat)
{
  size_t i;

  for (i = 0; i < n; i++)
    {
      if ((unsigned char)p[i] != pat)
        {
          return 0;
        }
    }

  return 1;
}

#define KFENCE_FUZZ_SLOTS 48
#define KFENCE_FUZZ_LIVE_CAP (6u * 1024u * 1024u)

struct kfence_fuzz_slot_s
{
  FAR char *p;
  size_t n;
  unsigned char pat;
  int is_str;
};

static unsigned int fuzz_rand(FAR unsigned int *state)
{
  unsigned int x = *state;

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

static size_t fuzz_size(FAR unsigned int *state)
{
  unsigned int r = fuzz_rand(state) % 100;

  if (r < 70)
    {
      return 1 + fuzz_rand(state) % 512;
    }

  if (r < 90)
    {
      return 513 + fuzz_rand(state) % 3584;
    }

  if (r < 97)
    {
      return 4097 + fuzz_rand(state) % 12288;
    }

  /* >16 KiB: bypasses quarantine, still tracked. */

  return 16385 + fuzz_rand(state) % 32768;
}

static int g_fuzz_err_prints;

static int fuzz_verify(FAR const struct kfence_fuzz_slot_s *s)
{
  size_t i;
  size_t lim = s->is_str ? s->n - 1 : s->n;

  if (s->is_str && (strlen(s->p) + 1 != s->n ||
                    s->p[s->n - 1] != '\0'))
    {
      if (g_fuzz_err_prints < 10)
        {
          g_fuzz_err_prints++;
          printf("KFENCE FUZZ error string n=%lu strlen=%lu\n",
                 (unsigned long)s->n,
                 (unsigned long)strlen(s->p));
        }

      return 0;
    }

  for (i = 0; i < lim; i++)
    {
      if ((unsigned char)s->p[i] != s->pat)
        {
          if (g_fuzz_err_prints < 10)
            {
              g_fuzz_err_prints++;
              printf("KFENCE FUZZ error pattern n=%lu is_str=%d "
                     "offset=%lu expect=0x%02x got=0x%02x\n",
                     (unsigned long)s->n, s->is_str,
                     (unsigned long)i, s->pat,
                     (unsigned char)s->p[i]);
            }

          return 0;
        }
    }

  return 1;
}

static void fuzz_flush_quarantine(void)
{
  int i;

  for (i = 0; i < 64; i++)
    {
      FAR char *p = malloc(48);

      if (p != NULL)
        {
          memset(p, 0x46, 48);
          free(p);
        }
    }
}

static int kfence_fuzz(int argc, FAR char *argv[])
{
  static struct kfence_fuzz_slot_s slots[KFENCE_FUZZ_SLOTS];
  unsigned int seed = 20261216u;
  unsigned int state;
  long ops = 20000;
  long i;
  unsigned int errors = 0;
  unsigned int alloc_fails = 0;
  unsigned int n_malloc = 0;
  unsigned int n_calloc = 0;
  unsigned int n_realloc = 0;
  unsigned int n_memalign = 0;
  unsigned int n_strdup = 0;
  unsigned int n_free = 0;
  size_t live = 0;
  unsigned int ov0;
  unsigned int uaf0;
  unsigned int df0;
  unsigned int ov1;
  unsigned int uaf1;
  unsigned int df1;
  int pass;

  if (argc > 2)
    {
      seed = (unsigned int)strtoul(argv[2], NULL, 0);
    }

  if (argc > 3)
    {
      ops = strtol(argv[3], NULL, 0);
    }

  if (seed == 0 || ops < 1 || ops > 500000)
    {
      printf("usage: kfence fuzz [seed != 0] "
             "[ops 1..500000] (default 20261216 20000)\n");
      return 1;
    }

  if (!mm_kfence_counters(NULL, &ov0, &uaf0, &df0))
    {
      printf("KFENCE FUZZ ABORT detector disabled\n");
      return 1;
    }

  memset(slots, 0, sizeof(slots));
  g_fuzz_err_prints = 0;
  state = seed;

  for (i = 0; i < ops; i++)
    {
      FAR struct kfence_fuzz_slot_s *s =
        &slots[fuzz_rand(&state) % KFENCE_FUZZ_SLOTS];
      unsigned int r = fuzz_rand(&state) % 100;

      if (s->p == NULL)
        {
          size_t n;
          FAR char *p = NULL;
          int is_str = 0;

          if (live > KFENCE_FUZZ_LIVE_CAP)
            {
              continue;
            }

          if (r < 15)
            {
              /* strdup of a pattern string, length 1..300. */

              char buf[320];
              size_t len = 1 + fuzz_rand(&state) % 300;
              unsigned char pat =
                (unsigned char)('a' + fuzz_rand(&state) % 26);

              memset(buf, pat, len);
              buf[len] = '\0';
              p = strdup(buf);
              n = len + 1;
              is_str = 1;
              n_strdup++;
              if (p != NULL &&
                  (strcmp(p, buf) != 0 || !mm_kfence_is_tracked(p)))
                {
                  errors++;
                }

              s->pat = pat;
            }
          else if (r < 35)
            {
              size_t elem = 1 + fuzz_rand(&state) % 64;
              size_t cnt = 1 + fuzz_rand(&state) % 64;
              size_t k;

              n = elem * cnt;
              p = calloc(cnt, elem);
              n_calloc++;
              if (p != NULL)
                {
                  for (k = 0; k < n; k++)
                    {
                      if (p[k] != 0)
                        {
                          errors++;
                          break;
                        }
                    }
                }

              s->pat = (unsigned char)(0x21 + (i & 0x3f));
              if (p != NULL)
                {
                  memset(p, s->pat, n);
                }
            }
          else if (r < 50)
            {
              size_t align = (size_t)8 << (fuzz_rand(&state) % 6);

              n = fuzz_size(&state);
              p = memalign(align, n);
              n_memalign++;
              if (p != NULL && (uintptr_t)p % align != 0)
                {
                  errors++;
                }

              s->pat = (unsigned char)(0x21 + (i & 0x3f));
              if (p != NULL)
                {
                  memset(p, s->pat, n);
                }
            }
          else if (r < 60)
            {
              n = fuzz_size(&state);
              p = realloc(NULL, n);
              n_realloc++;
              s->pat = (unsigned char)(0x21 + (i & 0x3f));
              if (p != NULL)
                {
                  memset(p, s->pat, n);
                }
            }
          else
            {
              n = fuzz_size(&state);
              p = malloc(n);
              n_malloc++;
              s->pat = (unsigned char)(0x21 + (i & 0x3f));
              if (p != NULL)
                {
                  memset(p, s->pat, n);
                }
            }

          if (p == NULL)
            {
              alloc_fails++;
              continue;
            }

          s->p = p;
          s->n = n;
          s->is_str = is_str;
          live += n;
        }
      else if (r < 40)
        {
          if (!fuzz_verify(s))
            {
              errors++;
            }

          live -= s->n;
          free(s->p);
          s->p = NULL;
          s->n = 0;
          n_free++;
        }
      else if (r < 75)
        {
          size_t n = fuzz_size(&state);
          FAR char *q;

          if (!fuzz_verify(s))
            {
              errors++;
            }

          if (r >= 70)
            {
              /* realloc(p, 0): NuttX returns a minimum chunk
               * (see kfence-legal realloc-null-zero); free it.
               */

              q = realloc(s->p, 0);
              n_realloc++;
              free(q);

              live -= s->n;
              s->p = NULL;
              s->n = 0;
              continue;
            }

          q = realloc(s->p, n);
          n_realloc++;
          if (q == NULL)
            {
              alloc_fails++;
              continue;
            }

          if (!conc_check(q, s->n < n ? s->n : n, s->pat) &&
              !s->is_str)
            {
              size_t k;
              size_t lim = s->n < n ? s->n : n;

              errors++;
              if (g_fuzz_err_prints < 10)
                {
                  g_fuzz_err_prints++;
                  for (k = 0; k < lim; k++)
                    {
                      if ((unsigned char)q[k] != s->pat)
                        {
                          break;
                        }
                    }

                  printf("KFENCE FUZZ error realloc-prefix "
                         "old=%lu new=%lu pat=0x%02x "
                         "bad_offset=%lu got=0x%02x moved=%d\n",
                         (unsigned long)s->n, (unsigned long)n,
                         s->pat, (unsigned long)k,
                         k < lim ? (unsigned char)q[k] : 0,
                         q != s->p);
                }
            }

          live = live - s->n + n;
          s->p = q;
          s->n = n;
          s->is_str = 0;
          s->pat = (unsigned char)(0x21 + (i & 0x3f));
          memset(s->p, s->pat, n);
        }
      else
        {
          if (!fuzz_verify(s))
            {
              errors++;
            }
        }
    }

  for (i = 0; i < KFENCE_FUZZ_SLOTS; i++)
    {
      if (slots[i].p != NULL)
        {
          if (!fuzz_verify(&slots[i]))
            {
              errors++;
            }

          free(slots[i].p);
          slots[i].p = NULL;
          n_free++;
        }
    }

  fuzz_flush_quarantine();
  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);

  pass = errors == 0 && alloc_fails == 0 &&
         ov1 == ov0 && uaf1 == uaf0 && df1 == df0;
  printf("KFENCE FUZZ SUMMARY seed=%u ops=%ld malloc=%u "
         "calloc=%u realloc=%u memalign=%u strdup=%u free=%u "
         "errors=%u alloc_fails=%u overflow_delta=%u "
         "uaf_delta=%u doublefree_delta=%u verdict=%s\n",
         seed, ops, n_malloc, n_calloc, n_realloc, n_memalign,
         n_strdup, n_free, errors, alloc_fails,
         ov1 - ov0, uaf1 - uaf0, df1 - df0,
         pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}

static int kfence_allocpath(void)
{
  unsigned int ov0;
  unsigned int uaf0;
  unsigned int df0;
  unsigned int ov1;
  unsigned int uaf1;
  unsigned int df1;
  unsigned int errors = 0;
  FAR char *p;
  FAR char *q;
  size_t i;
  int pass;

  if (!mm_kfence_counters(NULL, &ov0, &uaf0, &df0))
    {
      printf("KFENCE ALLOCPATH ABORT detector disabled\n");
      return 1;
    }

  /* calloc: tracked, zero-filled, legal realloc grow/shrink. */

  p = calloc(16, 64);
  printf("KFENCE ALLOCPATH calloc tracked=%d\n",
         p != NULL && mm_kfence_is_tracked(p));
  if (p == NULL || !mm_kfence_is_tracked(p))
    {
      errors++;
    }
  else
    {
      for (i = 0; i < 16 * 64; i++)
        {
          if (p[i] != 0)
            {
              errors++;
              break;
            }
        }

      memset(p, 0x51, 16 * 64);
      q = realloc(p, 2048);
      if (q == NULL || !conc_check(q, 1024, 0x51))
        {
          errors++;
        }

      p = q != NULL ? q : p;
      q = realloc(p, 128);
      if (q == NULL || !conc_check(q, 128, 0x51))
        {
          errors++;
        }

      free(q != NULL ? q : p);
    }

  /* calloc size overflow must fail cleanly, not wrap. */

  {
    volatile size_t huge_n = (size_t)-1 / 2 + 1;
    volatile size_t huge_elem = 4;

    p = calloc(huge_n, huge_elem);
  }

  printf("KFENCE ALLOCPATH calloc-overflow null=%d\n", p == NULL);
  if (p != NULL)
    {
      errors++;
      free(p);
    }

  /* strdup / strndup: tracked, content intact. */

  p = strdup("kfence-allocpath-string");
  printf("KFENCE ALLOCPATH strdup tracked=%d\n",
         p != NULL && mm_kfence_is_tracked(p));
  if (p == NULL || !mm_kfence_is_tracked(p) ||
      strcmp(p, "kfence-allocpath-string") != 0)
    {
      errors++;
    }

  free(p);

  p = strndup("kfence-allocpath-string", 6);
  printf("KFENCE ALLOCPATH strndup tracked=%d\n",
         p != NULL && mm_kfence_is_tracked(p));
  if (p == NULL || !mm_kfence_is_tracked(p) ||
      strcmp(p, "kfence") != 0)
    {
      errors++;
    }

  free(p);

  fuzz_flush_quarantine();
  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
  printf("KFENCE ALLOCPATH legal overflow_delta=%u "
         "uaf_delta=%u doublefree_delta=%u\n",
         ov1 - ov0, uaf1 - uaf0, df1 - df0);
  if (ov1 != ov0 || uaf1 != uaf0 || df1 != df0)
    {
      errors++;
    }

  /* Positive controls: one byte past the requested size of a
   * calloc block and of a strdup block.  Exactly two overflow
   * reports prove both paths record the true requested size.
   */

  p = calloc(16, 64);
  if (p == NULL || !mm_kfence_is_tracked(p))
    {
      errors++;
    }
  else
    {
      memset(p, 0x52, 16 * 64);
      {
        volatile size_t past = 16 * 64;

        test_write((FAR unsigned char *)p, past);
      }

      free(p);
    }

  {
    char buf[101];

    memset(buf, 's', 100);
    buf[100] = '\0';
    p = strdup(buf);
    if (p == NULL || !mm_kfence_is_tracked(p))
      {
        errors++;
      }
    else
      {
        test_write((FAR unsigned char *)p, 101);
        free(p);
      }
  }

  fuzz_flush_quarantine();
  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);

  pass = errors == 0 && ov1 - ov0 == 2 &&
         uaf1 == uaf0 && df1 == df0;
  printf("KFENCE ALLOCPATH SUMMARY errors=%u "
         "overflow_delta=%u expect_overflow=2 uaf_delta=%u "
         "doublefree_delta=%u verdict=%s\n",
         errors, ov1 - ov0, uaf1 - uaf0, df1 - df0,
         pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}

#define KFENCE_SOAK_MAX   12
#define KFENCE_SOAK_RING  8

struct kfence_soak_worker_s
{
  int id;
  volatile int done;
  unsigned int errors;
  unsigned int alloc_fails;
  unsigned long ops;
};

static struct kfence_soak_worker_s g_soak_workers[KFENCE_SOAK_MAX];
static volatile int g_soak_stop;

static int soak_worker(int argc, FAR char *argv[])
{
  FAR struct kfence_soak_worker_s *w =
    &g_soak_workers[atoi(argv[1])];
  FAR char *ring[KFENCE_SOAK_RING];
  size_t ring_sz[KFENCE_SOAK_RING];
  unsigned char ring_pat[KFENCE_SOAK_RING];
  unsigned int state = 0x9e3779b9u + (unsigned int)w->id * 99991u;
  unsigned long iter = 0;
  int i;

  memset(ring, 0, sizeof(ring));

  while (!g_soak_stop)
    {
      int slot = (int)(fuzz_rand(&state) % KFENCE_SOAK_RING);
      unsigned int r = fuzz_rand(&state) % 10;
      size_t n = 8 + fuzz_rand(&state) % 2040;
      unsigned char pat =
        (unsigned char)(0x30 + w->id * 7 + (iter & 0x1f));
      FAR char *p;

      iter++;

      if (ring[slot] != NULL)
        {
          if (!conc_check(ring[slot], ring_sz[slot],
                          ring_pat[slot]))
            {
              w->errors++;
            }

          if (r < 3)
            {
              FAR char *q = realloc(ring[slot], n);

              if (q == NULL)
                {
                  w->alloc_fails++;
                }
              else
                {
                  if (!conc_check(q,
                                  ring_sz[slot] < n ?
                                  ring_sz[slot] : n,
                                  ring_pat[slot]))
                    {
                      w->errors++;
                    }

                  memset(q, pat, n);
                  ring[slot] = q;
                  ring_sz[slot] = n;
                  ring_pat[slot] = pat;
                }

              w->ops++;
              continue;
            }

          free(ring[slot]);
          ring[slot] = NULL;
          w->ops++;
        }

      if (r < 2)
        {
          p = calloc(1 + fuzz_rand(&state) % 32,
                     1 + fuzz_rand(&state) % 64);
          if (p != NULL)
            {
              n = malloc_size(p);
              memset(p, pat, n);
            }
        }
      else if (r < 4)
        {
          size_t align = (size_t)16 << (fuzz_rand(&state) % 4);

          p = memalign(align, n);
          if (p != NULL && (uintptr_t)p % align != 0)
            {
              w->errors++;
            }

          if (p != NULL)
            {
              memset(p, pat, n);
            }
        }
      else
        {
          p = malloc(n);
          if (p != NULL)
            {
              memset(p, pat, n);
            }
        }

      if (p == NULL)
        {
          w->alloc_fails++;
          continue;
        }

      ring[slot] = p;
      ring_sz[slot] = n;
      ring_pat[slot] = pat;
      w->ops++;

      if ((iter & 63) == 63)
        {
          usleep(50);
        }
      else if ((iter & 7) == 7)
        {
          sched_yield();
        }
    }

  for (i = 0; i < KFENCE_SOAK_RING; i++)
    {
      if (ring[i] != NULL)
        {
          if (!conc_check(ring[i], ring_sz[i], ring_pat[i]))
            {
              w->errors++;
            }

          free(ring[i]);
        }
    }

  w->done = 1;
  return 0;
}

static int kfence_soak(int seconds, int ntasks)
{
  unsigned int ov0;
  unsigned int uaf0;
  unsigned int df0;
  unsigned int ov1;
  unsigned int uaf1;
  unsigned int df1;
  unsigned int errors = 0;
  unsigned int alloc_fails = 0;
  unsigned long ops = 0;
  int waited_ms;
  int i;
  int pass;

  if (!mm_kfence_counters(NULL, &ov0, &uaf0, &df0))
    {
      printf("KFENCE SOAK ABORT detector disabled\n");
      return 1;
    }

  memset(g_soak_workers, 0, sizeof(g_soak_workers));
  g_soak_stop = 0;

  printf("KFENCE SOAK start seconds=%d tasks=%d "
         "(expect zero reports)\n", seconds, ntasks);

  for (i = 0; i < ntasks; i++)
    {
      char name[16];
      char idarg[4];
      FAR char *args[2];
      int pid;

      g_soak_workers[i].id = i;
      snprintf(name, sizeof(name), "kfence-soak%d", i);
      snprintf(idarg, sizeof(idarg), "%d", i);
      args[0] = idarg;
      args[1] = NULL;
      pid = task_create(name, 100, 8192, soak_worker, args);
      if (pid < 0)
        {
          printf("KFENCE SOAK task_create %d failed pid=%d\n",
                 i, pid);
          g_soak_workers[i].done = 1;
          errors++;
        }
    }

  for (i = 0; i < seconds; i++)
    {
      usleep(1000000);
    }

  g_soak_stop = 1;

  waited_ms = 0;
  for (; ; )
    {
      int all_done = 1;

      for (i = 0; i < ntasks; i++)
        {
          if (!g_soak_workers[i].done)
            {
              all_done = 0;
            }
        }

      if (all_done || waited_ms >= 30000)
        {
          break;
        }

      usleep(10000);
      waited_ms += 10;
    }

  if (waited_ms >= 30000)
    {
      printf("KFENCE SOAK TIMEOUT after %d ms\n", waited_ms);
      errors++;
    }

  fuzz_flush_quarantine();

  for (i = 0; i < ntasks; i++)
    {
      errors += g_soak_workers[i].errors;
      alloc_fails += g_soak_workers[i].alloc_fails;
      ops += g_soak_workers[i].ops;
      printf("KFENCE SOAK worker=%d ops=%lu errors=%u "
             "alloc_fails=%u\n",
             i, g_soak_workers[i].ops,
             g_soak_workers[i].errors,
             g_soak_workers[i].alloc_fails);
    }

  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);

  pass = errors == 0 && alloc_fails == 0 &&
         ov1 == ov0 && uaf1 == uaf0 && df1 == df0;
  printf("KFENCE SOAK SUMMARY seconds=%d tasks=%d ops=%lu "
         "errors=%u alloc_fails=%u overflow_delta=%u "
         "uaf_delta=%u doublefree_delta=%u verdict=%s\n",
         seconds, ntasks, ops, errors, alloc_fails,
         ov1 - ov0, uaf1 - uaf0, df1 - df0,
         pass ? "PASS" : "FAIL");
  return pass ? 0 : 1;
}

static int kfence_frag(void)
{
  struct mallinfo mi = mallinfo();
  long long largest_arena_pm =
    mi.arena > 0 ? (long long)mi.mxordblk * 1000 / mi.arena : 0;
  long long largest_free_pm =
    mi.fordblks > 0 ?
      (long long)mi.mxordblk * 1000 / mi.fordblks : 1000;
  int ok = mi.arena > 0 &&
           mi.mxordblk <= mi.arena &&
           mi.mxordblk <= mi.fordblks &&
           largest_arena_pm >= 0 && largest_arena_pm <= 1000 &&
           largest_free_pm >= 0 && largest_free_pm <= 1000;

  printf("KFENCE FRAG arena=%d uordblks=%d fordblks=%d "
         "largest_free=%d free_chunks=%d "
         "largest_free_permille_arena=%lld "
         "largest_free_permille_free=%lld "
         "frag_permille=%lld verdict=%s\n",
         mi.arena, mi.uordblks, mi.fordblks, mi.mxordblk,
         mi.ordblks, largest_arena_pm, largest_free_pm,
         1000 - largest_free_pm, ok ? "PASS" : "FAIL");
  mm_kfence_stats();
  return ok ? 0 : 1;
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

static int leak_fdemo_score(int feats, FAR const int *weights)
{
  int score = 0;
  int i;

  for (i = 0; i < 5; i++)
    {
      if ((feats & (1 << i)) != 0)
        {
          score += weights[i];
        }
    }

  return score;
}

static bool leak_fdemo_observe(int scan, int expected)
{
  struct mm_kfence_leak_observation_s obs;
  unsigned long long bytes;
  unsigned int count;
  unsigned int first;
  unsigned int epoch;
  int weights[5];
  int groups;
  int pid;
  int score;
  int feats;
  int different = 0;
  int i;

  groups = mm_kfence_leak_observe_group(0, &obs);
  if (groups < FDEMO_SITES || mm_kfence_leak_get_weights(weights) != 1 ||
      mm_kfence_leak_observe_group(-1, &obs) != -EINVAL ||
      mm_kfence_leak_observe_group(0, NULL) != -EINVAL)
    {
      return false;
    }

  epoch = obs.epoch;
  for (i = 0; i < groups; i++)
    {
      if (mm_kfence_leak_observe_group(i, &obs) != groups ||
          obs.epoch != epoch || obs.scan_seq != (unsigned int)scan ||
          mm_kfence_leak_last_group(i, &pid, &count, &bytes, &score,
                                    &feats, &first) != groups ||
          obs.pid != pid || obs.count != count || obs.bytes != bytes ||
          obs.retained_score != score || obs.retained_feats != feats ||
          obs.first_over_seq != first ||
          obs.current_score != leak_fdemo_score(obs.current_feats,
                                                weights) ||
          obs.retained_score != leak_fdemo_score(obs.retained_feats,
                                                 weights))
        {
          return false;
        }

      if (obs.current_score != obs.retained_score)
        {
          if (obs.current_feats != 1 || obs.current_score != weights[0] ||
              obs.retained_feats != 7 ||
              obs.retained_score != weights[0] + weights[1] + weights[2] ||
              first == 0 || first >= (unsigned int)scan)
            {
              return false;
            }

          different++;
        }
    }

  printf("KFENCE LEAK FDEMO observation scan%d groups=%d "
         "different=%d expected=%d current=%d retained=%d\n",
         scan, groups, different, expected, weights[0],
         weights[0] + weights[1] + weights[2]);
  return different == expected &&
         mm_kfence_leak_observe_group(groups, &obs) == -EINVAL;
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
         (scan != 3 || wait >= 1) &&
         leak_fdemo_observe(scan, scan < 3 ? 0 : scan < 5 ? 7 : 2);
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
  struct mm_kfence_leak_observation_s obs;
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
  ok = mm_kfence_leak_observe_group(0, &obs) == -EINVAL && ok;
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

static bool leak_bench_scans(FAR const char *name,
                             FAR long long *median)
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

  if (median != NULL)
    {
      *median = samples[BENCH_SCANS / 2];
    }

  printf("KFENCE LEAKBENCH %s runs=%d min_us=%lu "
         "median_us=%lu max_us=%lu\n", name, BENCH_SCANS,
         (unsigned long)samples[0], (unsigned long)samples[BENCH_SCANS / 2],
         (unsigned long)samples[BENCH_SCANS - 1]);
  return true;
}

static int kfence_leak_bench(bool compare)
{
  FAR void **blocks;
  long long summary = 0;
  long long verbose = 0;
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

  if (!compare && (mm_kfence_leak_set_verbose(1) < 0 ||
                   !leak_bench_scans("scan_empty", NULL)))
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
  if (compare)
    {
      complete = mm_kfence_leak_set_verbose(0) >= 0 &&
                 leak_bench_scans("summary", &summary) &&
                 mm_kfence_leak_set_verbose(1) >= 0 &&
                 leak_bench_scans("verbose", &verbose);
    }
  else
    {
      complete = leak_bench_scans("scan_128groups_768objects", NULL);
    }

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

  if (compare)
    {
      complete = summary > 0 && verbose >= 2 * summary;
      printf("KFENCE SCANBENCH SUMMARY groups=%d objects=%d "
             "summary_median_us=%lld verbose_median_us=%lld "
             "ratio_permille=%lld verdict=%s\n", BENCH_SITES,
             BENCH_SITES * BENCH_PER_SITE, summary, verbose,
             summary > 0 ? verbose * 1000 / summary : 0,
             complete ? "PASS" : "FAIL");
      return complete ? EXIT_SUCCESS : EXIT_FAILURE;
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

static int g_leak_warn_sum;

static int leak_scan_counted(void)
{
  int w = mm_kfence_leak_scan();

  if (w > 0)
    {
      g_leak_warn_sum += w;
    }

  return w;
}

#define KFENCE_LEAK_MALIGN_A_N 8
#define KFENCE_LEAK_MALIGN_B_N 30

static FAR void *g_leak_malign_a[KFENCE_LEAK_MALIGN_A_N];
static FAR void *g_leak_malign_b[KFENCE_LEAK_MALIGN_B_N];

static noinline_function FAR void *leak_malign_cache_alloc(void)
{
  return memalign(64, 64);
}

/* Same size every time: memalign's internal path (and thus the
 * alloc_bt grouping frames) can vary with request size, which
 * split a growing-size backlog into two groups in testing.
 * Same-size sustained growth warns via T+N+S at scan 3.
 */

static noinline_function FAR void *leak_malign_leak_alloc(void)
{
  return memalign(64, 128);
}

/* All phases allocate through this one helper so the
 * alloc_bt grouping frames are identical across phases;
 * separate loops in kfence_leak_malign split the backlog
 * into one group per phase (memalign has one more internal
 * frame than malloc, so the caller frame lands in the key).
 * The helper itself must be noinline: at O2 it inlines into
 * the three call sites and the split returns (measured).
 */

static noinline_function void
leak_malign_alloc_range(int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      g_leak_malign_b[i] = leak_malign_leak_alloc();
    }
}

static int kfence_leak_malign(void)
{
  g_leak_warn_sum = 0;
  int i;

  for (i = 0; i < KFENCE_LEAK_MALIGN_A_N; i++)
    {
      free(g_leak_malign_a[i]);
      g_leak_malign_a[i] = NULL;
    }

  for (i = 0; i < KFENCE_LEAK_MALIGN_B_N; i++)
    {
      free(g_leak_malign_b[i]);
      g_leak_malign_b[i] = NULL;
    }

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; i < KFENCE_LEAK_MALIGN_A_N; i++)
    {
      g_leak_malign_a[i] = leak_malign_cache_alloc();
    }

  leak_malign_alloc_range(0, 10);

  printf("KFENCE LEAK MALIGN scan1 baseline "
         "(expect warnings=0)\n");
  leak_scan_counted();

  usleep(2200000);

  leak_malign_alloc_range(10, 20);

  printf("KFENCE LEAK MALIGN scan2 first growth "
         "(expect warnings=0, backlog score=50 S=0)\n");
  leak_scan_counted();

  leak_malign_alloc_range(20, KFENCE_LEAK_MALIGN_B_N);

  printf("KFENCE LEAK MALIGN scan3 sustained "
         "(expect warnings=1, backlog score=70 S=1, "
         "stable cache score=20)\n");
  leak_scan_counted();
  mm_kfence_leak_stop();
  printf("KFENCE LEAK MALIGN DONE warnings=%d expect=%d "
         "verdict=%s\n",
         g_leak_warn_sum, 1,
         g_leak_warn_sum == 1 ? "PASS" : "FAIL");
  return g_leak_warn_sum == 1 ? 0 : 1;
}

#define KFENCE_TREND_CACHE_N   8
#define KFENCE_TREND_BACKLOG_N 30
#define KFENCE_TREND_SCANS     3

static FAR void *g_trend_cache[KFENCE_TREND_CACHE_N];
static FAR void *g_trend_backlog[KFENCE_TREND_BACKLOG_N];

static noinline_function FAR void *trend_cache_alloc(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x71;
    }

  return p;
}

static noinline_function FAR void *trend_backlog_alloc(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x72;
      p[1] = 0x72;
    }

  return p;
}

static noinline_function void
trend_alloc_range(int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      g_trend_backlog[i] = trend_backlog_alloc();
    }
}

static int trend_score_of(unsigned int count,
                          unsigned long long bytes)
{
  int idx;

  for (idx = 0; ; idx++)
    {
      unsigned int c;
      unsigned long long b;
      int score;

      if (mm_kfence_leak_last_group(idx, NULL, &c, &b,
                                    &score, NULL, NULL) < 0)
        {
          return -999;
        }

      if (c == count && b == bytes)
        {
          return score;
        }
    }
}

static int kfence_leak_trend(void)
{
  static const unsigned int backlog_count[KFENCE_TREND_SCANS] =
    {
      10, 20, 30
    };

  static const int cache_expect[KFENCE_TREND_SCANS] =
    {
      0, 20, 20
    };

  static const int backlog_expect[KFENCE_TREND_SCANS] =
    {
      0, 50, 70
    };

  int cache_score[KFENCE_TREND_SCANS];
  int backlog_score[KFENCE_TREND_SCANS];
  int warn[KFENCE_TREND_SCANS];
  int ok = 1;
  int i;
  int scan;

  g_leak_warn_sum = 0;
  for (i = 0; i < KFENCE_TREND_CACHE_N; i++)
    {
      free(g_trend_cache[i]);
      g_trend_cache[i] = NULL;
    }

  for (i = 0; i < KFENCE_TREND_BACKLOG_N; i++)
    {
      free(g_trend_backlog[i]);
      g_trend_backlog[i] = NULL;
    }

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; i < KFENCE_TREND_CACHE_N; i++)
    {
      g_trend_cache[i] = trend_cache_alloc();
      ok = ok && g_trend_cache[i] != NULL;
    }

  trend_alloc_range(0, 10);
  for (scan = 0; scan < KFENCE_TREND_SCANS; scan++)
    {
      if (scan == 1)
        {
          usleep(2200000);
          trend_alloc_range(10, 20);
        }
      else if (scan == 2)
        {
          trend_alloc_range(20, KFENCE_TREND_BACKLOG_N);
        }

      warn[scan] = leak_scan_counted();
      cache_score[scan] = trend_score_of(KFENCE_TREND_CACHE_N,
                                         KFENCE_TREND_CACHE_N * 64);
      backlog_score[scan] =
        trend_score_of(backlog_count[scan],
                       backlog_count[scan] * 64);
      ok = ok && cache_score[scan] == cache_expect[scan] &&
           backlog_score[scan] == backlog_expect[scan] &&
           warn[scan] == (scan == 2 ? 1 : 0);
    }

  mm_kfence_leak_stop();

  printf("KFENCE TREND_CSV shape,scan,objects,bytes,score\n");
  for (scan = 0; scan < KFENCE_TREND_SCANS; scan++)
    {
      printf("KFENCE TREND_CSV stable-cache,%d,%d,%d,%d\n",
             scan + 1, KFENCE_TREND_CACHE_N,
             KFENCE_TREND_CACHE_N * 64, cache_score[scan]);
      printf("KFENCE TREND_CSV same-size-backlog,%d,%u,%u,%d\n",
             scan + 1, backlog_count[scan],
             backlog_count[scan] * 64, backlog_score[scan]);
    }

  for (i = 0; i < KFENCE_TREND_CACHE_N; i++)
    {
      free(g_trend_cache[i]);
      g_trend_cache[i] = NULL;
    }

  for (i = 0; i < KFENCE_TREND_BACKLOG_N; i++)
    {
      free(g_trend_backlog[i]);
      g_trend_backlog[i] = NULL;
    }

  ok = ok && g_leak_warn_sum == 1;
  printf("KFENCE LEAK TREND DONE warnings=%d expect=1 "
         "verdict=%s\n", g_leak_warn_sum,
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#define KFENCE_EPOCH_N 30

static FAR void *g_epoch[KFENCE_EPOCH_N];

static noinline_function FAR void *epoch_alloc(int i)
{
  FAR unsigned char *p = malloc(64 + i * 32);

  if (p != NULL)
    {
      p[0] = 0x73;
      p[1] = 0x73;
      p[2] = 0x73;
    }

  return p;
}

static noinline_function void
epoch_alloc_range(int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      g_epoch[i] = epoch_alloc(i);
    }
}

static void epoch_free_all(void)
{
  int i;

  for (i = 0; i < KFENCE_EPOCH_N; i++)
    {
      free(g_epoch[i]);
      g_epoch[i] = NULL;
    }
}

static int kfence_leak_epoch(void)
{
  int ok = 1;
  int w;
  int score;

  g_leak_warn_sum = 0;
  epoch_free_all();

  /* Epoch 1: warn once, then suppressed repeat. */

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  epoch_alloc_range(0, 10);
  w = leak_scan_counted();
  ok = ok && w == 0;

  usleep(2200000);
  epoch_alloc_range(10, 20);
  w = leak_scan_counted();
  ok = ok && w == 1;
  printf("KFENCE LEAK EPOCH epoch1 scan2 warnings=%d "
         "(expect 1)\n", w);

  epoch_alloc_range(20, KFENCE_EPOCH_N);
  w = leak_scan_counted();
  score = trend_score_of(KFENCE_EPOCH_N, 15840);
  ok = ok && w == 1 && score == 90 &&
       mm_kfence_leak_last_suppressed() == 1;
  printf("KFENCE LEAK EPOCH epoch1 scan3 warnings=%d "
         "suppressed=%d score=%d (expect 1 counted, "
         "1 suppressed, score=90, no second WARN)\n",
         w, mm_kfence_leak_last_suppressed(), score);
  mm_kfence_leak_stop();
  epoch_free_all();

  /* Epoch 2: identical pattern warns again, exactly once. */

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  epoch_alloc_range(0, 10);
  w = leak_scan_counted();
  ok = ok && w == 0;

  usleep(2200000);
  epoch_alloc_range(10, 20);
  w = leak_scan_counted();
  ok = ok && w == 1;
  printf("KFENCE LEAK EPOCH epoch2 scan2 warnings=%d "
         "(expect 1 again, dedup is per-epoch)\n", w);
  mm_kfence_leak_stop();
  epoch_free_all();

  ok = ok && g_leak_warn_sum == 3;
  printf("KFENCE LEAK EPOCH DONE warnings=%d expect=3 "
         "(2 shown + 1 suppressed) verdict=%s\n",
         g_leak_warn_sum,
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#define KFENCE_BIG_CACHE_N 8
#define KFENCE_BIG_N       4
#define KFENCE_BIG_SIZE    20000

static FAR void *g_big_cache[KFENCE_BIG_CACHE_N];
static FAR void *g_big[KFENCE_BIG_N];

static noinline_function FAR void *big_cache_alloc(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x74;
    }

  return p;
}

static noinline_function FAR void *big_alloc(void)
{
  FAR unsigned char *p = malloc(KFENCE_BIG_SIZE);

  if (p != NULL)
    {
      p[0] = 0x75;
      p[1] = 0x75;
    }

  return p;
}

static int kfence_leak_big(void)
{
  int ok = 1;
  int w;
  int big_objects = -1;
  unsigned long long big_bytes = 0;
  int i;

  g_leak_warn_sum = 0;
  for (i = 0; i < KFENCE_BIG_CACHE_N; i++)
    {
      free(g_big_cache[i]);
      g_big_cache[i] = NULL;
    }

  for (i = 0; i < KFENCE_BIG_N; i++)
    {
      free(g_big[i]);
      g_big[i] = NULL;
    }

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  for (i = 0; i < KFENCE_BIG_CACHE_N; i++)
    {
      g_big_cache[i] = big_cache_alloc();
      ok = ok && g_big_cache[i] != NULL;
    }

  for (i = 0; i < 2; i++)
    {
      g_big[i] = big_alloc();
      ok = ok && g_big[i] != NULL &&
           mm_kfence_is_tracked(g_big[i]);
    }

  w = leak_scan_counted();
  ok = ok && w == 0 &&
       mm_kfence_leak_last_big(&big_objects, &big_bytes) == 1 &&
       big_objects == 2 && big_bytes == 2 * KFENCE_BIG_SIZE;
  printf("KFENCE LEAK BIG scan1 warnings=%d big_objects=%d "
         "big_bytes=%llu (expect 0/2/%d, hint line above)\n",
         w, big_objects, big_bytes, 2 * KFENCE_BIG_SIZE);

  for (i = 2; i < KFENCE_BIG_N; i++)
    {
      g_big[i] = big_alloc();
      ok = ok && g_big[i] != NULL &&
           mm_kfence_is_tracked(g_big[i]);
    }

  w = leak_scan_counted();
  ok = ok && w == 0 &&
       mm_kfence_leak_last_big(&big_objects, &big_bytes) == 1 &&
       big_objects == KFENCE_BIG_N &&
       big_bytes == KFENCE_BIG_N * KFENCE_BIG_SIZE;
  printf("KFENCE LEAK BIG scan2 warnings=%d big_objects=%d "
         "big_bytes=%llu (expect 0/%d/%d, growth cannot "
         "warn)\n", w, big_objects, big_bytes, KFENCE_BIG_N,
         KFENCE_BIG_N * KFENCE_BIG_SIZE);
  mm_kfence_leak_stop();

  for (i = 0; i < KFENCE_BIG_CACHE_N; i++)
    {
      free(g_big_cache[i]);
      g_big_cache[i] = NULL;
    }

  for (i = 0; i < KFENCE_BIG_N; i++)
    {
      free(g_big[i]);
      g_big[i] = NULL;
    }

  ok = ok && g_leak_warn_sum == 0;
  printf("KFENCE LEAK BIG DONE warnings=%d expect=0 "
         "verdict=%s\n", g_leak_warn_sum,
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
#define KFENCE_HOLDOUT_CACHE_N 30
#define KFENCE_HOLDOUT_HAND_N  20
#define KFENCE_HOLDOUT_SCANS   4

static FAR void *g_holdout_cache[KFENCE_HOLDOUT_CACHE_N];
static FAR void *g_holdout_hand[KFENCE_HOLDOUT_HAND_N];
static FAR void *g_holdout_single;
static volatile int g_holdout_phase; /* 0 idle 1 alloc 2 go 3 done */

static noinline_function FAR void *holdout_cache_alloc(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x76;
    }

  return p;
}

static noinline_function FAR void *holdout_hand_alloc(void)
{
  FAR unsigned char *p = malloc(96);

  if (p != NULL)
    {
      p[0] = 0x77;
      p[1] = 0x77;
    }

  return p;
}

static noinline_function FAR void *holdout_single_alloc(void)
{
  FAR unsigned char *p = malloc(128);

  if (p != NULL)
    {
      p[0] = 0x78;
      p[1] = 0x78;
      p[2] = 0x78;
    }

  return p;
}

static noinline_function void
holdout_cache_range(int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      g_holdout_cache[i] = holdout_cache_alloc();
    }
}

static noinline_function void
holdout_hand_range(int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      g_holdout_hand[i] = holdout_hand_alloc();
    }
}

static int holdout_child(int argc, FAR char *argv[])
{
  while (g_holdout_phase < 1)
    {
      usleep(10000);
    }

  holdout_hand_range(0, 10);
  g_holdout_phase = 2;

  while (g_holdout_phase < 3)
    {
      usleep(10000);
    }

  holdout_hand_range(10, KFENCE_HOLDOUT_HAND_N);
  g_holdout_phase = 4;

  /* Exit: ownership passes to main by design (handoff). */

  return 0;
}

static int holdout_group(unsigned int count,
                         unsigned long long bytes,
                         FAR int *score,
                         FAR unsigned int *first_over)
{
  int idx;

  for (idx = 0; ; idx++)
    {
      unsigned int c;
      unsigned long long b;
      int s;
      unsigned int first_scan;

      if (mm_kfence_leak_last_group(idx, NULL, &c, &b,
                                    &s, NULL, &first_scan) < 0)
        {
          return 0;
        }

      if (c == count && b == bytes)
        {
          *score = s;
          *first_over = first_scan;
          return 1;
        }
    }
}

static void holdout_free_all(void)
{
  int i;

  for (i = 0; i < KFENCE_HOLDOUT_CACHE_N; i++)
    {
      free(g_holdout_cache[i]);
      g_holdout_cache[i] = NULL;
    }

  for (i = 0; i < KFENCE_HOLDOUT_HAND_N; i++)
    {
      free(g_holdout_hand[i]);
      g_holdout_hand[i] = NULL;
    }

  free(g_holdout_single);
  g_holdout_single = NULL;
}

static int kfence_leak_holdout(void)
{
  static const unsigned int cache_count[KFENCE_HOLDOUT_SCANS] =
    {
      10, 20, 30, 30
    };

  static const unsigned int hand_count[KFENCE_HOLDOUT_SCANS] =
    {
      10, 20, 20, 20
    };

  static const int cache_expect[KFENCE_HOLDOUT_SCANS] =
    {
      0, 50, 70, 20
    };

  static const int hand_expect[KFENCE_HOLDOUT_SCANS] =
    {
      0, 80, 50, 50
    };

  static const int single_expect[KFENCE_HOLDOUT_SCANS] =
    {
      0, 20, 20, 20
    };

  static const int warn_expect[KFENCE_HOLDOUT_SCANS] =
    {
      0, 1, 1, 0
    };

  int cache_score[KFENCE_HOLDOUT_SCANS];
  int hand_score[KFENCE_HOLDOUT_SCANS];
  int single_score[KFENCE_HOLDOUT_SCANS];
  unsigned int cache_first = 0;
  unsigned int hand_first = 0;
  unsigned int single_first = 0;
  int cache_first_rel = 0;
  int hand_first_rel = 0;
  int single_first_rel = 0;
  int warn[KFENCE_HOLDOUT_SCANS];
  int ok = 1;
  int pid;
  int waited_ms;
  int scan;

  g_leak_warn_sum = 0;
  holdout_free_all();
  g_holdout_phase = 0;

  pid = task_create("kfence-holdout", 100, 4096,
                    holdout_child, NULL);
  if (pid < 0)
    {
      printf("KFENCE LEAK HOLDOUT task_create failed pid=%d\n",
             pid);
      return 1;
    }

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  holdout_cache_range(0, 10);
  g_holdout_single = holdout_single_alloc();
  ok = ok && g_holdout_single != NULL;
  g_holdout_phase = 1;

  waited_ms = 0;
  while (g_holdout_phase < 2 && waited_ms < 5000)
    {
      usleep(10000);
      waited_ms += 10;
    }

  ok = ok && g_holdout_phase >= 2;

  for (scan = 0; scan < KFENCE_HOLDOUT_SCANS; scan++)
    {
      if (scan == 1)
        {
          usleep(2200000);
          holdout_cache_range(10, 20);
          g_holdout_phase = 3;
          waited_ms = 0;
          while (g_holdout_phase < 4 && waited_ms < 5000)
            {
              usleep(10000);
              waited_ms += 10;
            }

          ok = ok && g_holdout_phase >= 4;
          usleep(300000); /* child TCB disappears */
        }
      else if (scan == 2)
        {
          holdout_cache_range(20, KFENCE_HOLDOUT_CACHE_N);
        }

      warn[scan] = leak_scan_counted();
      ok = ok && holdout_group(cache_count[scan],
                               cache_count[scan] * 64,
                               &cache_score[scan],
                               &cache_first);
      ok = ok && holdout_group(hand_count[scan],
                               hand_count[scan] * 96,
                               &hand_score[scan],
                               &hand_first);
      ok = ok && holdout_group(1, 128, &single_score[scan],
                               &single_first);
      if (cache_first_rel == 0 && cache_score[scan] > 60)
        {
          cache_first_rel = scan + 1;
        }

      if (hand_first_rel == 0 && hand_score[scan] > 60)
        {
          hand_first_rel = scan + 1;
        }

      if (single_first_rel == 0 && single_score[scan] > 60)
        {
          single_first_rel = scan + 1;
        }

      ok = ok && cache_score[scan] == cache_expect[scan] &&
           hand_score[scan] == hand_expect[scan] &&
           single_score[scan] == single_expect[scan] &&
           warn[scan] == warn_expect[scan];
      printf("KFENCE LEAK HOLDOUT scan%d warnings=%d "
             "capped-cache=%d task-handoff=%d "
             "single-leftover=%d\n",
             scan + 1, warn[scan], cache_score[scan],
             hand_score[scan], single_score[scan]);
    }

  mm_kfence_leak_stop();
  holdout_free_all();

  /* first_over_seq is a global scan sequence across epochs
   * (standalone epoch 1 gives 3/2/0; inside kfence-all the
   * raw values are offset by earlier demos), so assert the
   * relative first-over scan and the raw ordering instead.
   */

  ok = ok && g_leak_warn_sum == 2 &&
       cache_first_rel == 3 && hand_first_rel == 2 &&
       single_first_rel == 0 && single_first == 0 &&
       hand_first > 0 && cache_first == hand_first + 1;
  printf("KFENCE LEAK HOLDOUT capped-cache class=legal "
         "scores=%d/%d/%d/%d first_over_scan=%d "
         "first_over_seq=%u outcome=false_alarm_at_cap\n",
         cache_score[0], cache_score[1], cache_score[2],
         cache_score[3], cache_first_rel, cache_first);
  printf("KFENCE LEAK HOLDOUT task-handoff class=legal "
         "scores=%d/%d/%d/%d first_over_scan=%d "
         "first_over_seq=%u "
         "outcome=false_alarm_handoff_invisible\n",
         hand_score[0], hand_score[1], hand_score[2],
         hand_score[3], hand_first_rel, hand_first);
  printf("KFENCE LEAK HOLDOUT single-leftover "
         "class=leak_if_unfreed scores=%d/%d/%d/%d "
         "first_over_scan=%d first_over_seq=%u "
         "outcome=miss_static_single\n",
         single_score[0], single_score[1], single_score[2],
         single_score[3], single_first_rel, single_first);
  printf("KFENCE LEAK HOLDOUT DONE warnings=%d expect=2 "
         "false_alarms=2 misses=1 verdict=%s\n",
         g_leak_warn_sum, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#ifndef CONFIG_DISABLE_PTHREAD
#define KFENCE_EVAL_GROUPS   11
#define KFENCE_EVAL_SCANS    4
#define KFENCE_EVAL_VARIANTS 6
#define KFENCE_EVAL_MAXN     40
#define KFENCE_ROW(...)      {__VA_ARGS__}

/* One noinline allocator per group so each group is its own
 * (pid, call-site) group; only varsize-leak uses the size
 * argument, the rest allocate their fixed block size.
 */

#define KFENCE_EVAL_ALLOC(name, sz)                                       \
  static noinline_function FAR void *name(size_t s)                       \
  {                                                                       \
    FAR unsigned char *p = malloc(sz);                                    \
    (void)s;                                                              \
    if (p != NULL)                                                        \
      {                                                                   \
        p[0] = 0x40;                                                      \
      }                                                                   \
    return p;                                                             \
  }

KFENCE_EVAL_ALLOC(eval_alloc_cache, 64)
KFENCE_EVAL_ALLOC(eval_alloc_warmup, 80)
KFENCE_EVAL_ALLOC(eval_alloc_pool, 96)
KFENCE_EVAL_ALLOC(eval_alloc_handoff, 112)
KFENCE_EVAL_ALLOC(eval_alloc_burst, 128)
KFENCE_EVAL_ALLOC(eval_alloc_fixed, 144)
KFENCE_EVAL_ALLOC(eval_alloc_slow, 176)
KFENCE_EVAL_ALLOC(eval_alloc_exit, 192)
KFENCE_EVAL_ALLOC(eval_alloc_multi_a, 208)
KFENCE_EVAL_ALLOC(eval_alloc_multi_b, 224)

static noinline_function FAR void *eval_alloc_varsize(size_t s)
{
  FAR unsigned char *p = malloc(s);

  if (p != NULL)
    {
      p[0] = 0x40;
      p[1] = 0x40;
    }

  return p;
}

typedef CODE FAR void *(*eval_alloc_fn)(size_t);

static const eval_alloc_fn g_eval_alloc[KFENCE_EVAL_GROUPS] =
{
  eval_alloc_cache, eval_alloc_warmup, eval_alloc_pool,
  eval_alloc_handoff, eval_alloc_burst, eval_alloc_fixed,
  eval_alloc_varsize, eval_alloc_slow, eval_alloc_exit,
  eval_alloc_multi_a, eval_alloc_multi_b
};

static FAR const char *const g_eval_name[KFENCE_EVAL_GROUPS] =
{
  "periodic-cache", "phase-warmup", "object-pool",
  "task-handoff", "burst-release", "fixed-leak",
  "varsize-leak", "slow-leak", "exit-leftover",
  "multisite-a", "multisite-b"
};

static const int g_eval_class[KFENCE_EVAL_GROUPS] =
{
  0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1
};

static const unsigned int g_eval_size[KFENCE_EVAL_GROUPS] =
{
  64, 80, 96, 112, 128, 144, 160, 176, 192, 208, 224
};

static const unsigned int
  g_eval_target[KFENCE_EVAL_GROUPS][KFENCE_EVAL_SCANS] =
{
  KFENCE_ROW(12, 12, 12, 12),
  KFENCE_ROW(8, 16, 16, 16),
  KFENCE_ROW(20, 20, 15, 20),
  KFENCE_ROW(10, 10, 10, 10),
  KFENCE_ROW(6, 18,  6,  6),
  KFENCE_ROW(10, 20, 30, 40),
  KFENCE_ROW(10, 20, 30, 40),
  KFENCE_ROW(20, 21, 22, 23),
  KFENCE_ROW(6, 12, 12, 12),
  KFENCE_ROW(8, 16, 24, 32),
  KFENCE_ROW(8, 16, 24, 32)
};

/* varsize-leak bytes per scan (mean size grows); every other
 * group's bytes are target * fixed size.  All (count, bytes)
 * signatures are unique per scan, as in calib/holdout.
 */

static const unsigned long long g_eval_varsize_bytes[KFENCE_EVAL_SCANS] =
{
  1600, 4800, 8000, 11200
};

static const int g_eval_base_scores[KFENCE_EVAL_GROUPS]
                                  [KFENCE_EVAL_SCANS] =
{
  KFENCE_ROW(0, 20, 20, 20),
  KFENCE_ROW(0, 50, 20, 20),
  KFENCE_ROW(0, 20, 20, 50),
  KFENCE_ROW(30, 50, 50, 50),
  KFENCE_ROW(0, 50, 20, 20),
  KFENCE_ROW(0, 50, 70, 70),
  KFENCE_ROW(0, 70, 90, 90),
  KFENCE_ROW(0, 50, 70, 70),
  KFENCE_ROW(0, 80, 50, 50),
  KFENCE_ROW(0, 50, 70, 70),
  KFENCE_ROW(0, 50, 70, 70)
};

/* Pre-registered first-over scan per variant (0 = never):
 * full, -T, -N, -B, -E, -S.
 */

static const int g_eval_expect_first[KFENCE_EVAL_VARIANTS]
                                    [KFENCE_EVAL_GROUPS] =
{
  KFENCE_ROW(0, 0, 0, 0, 0, 3, 2, 3, 2, 3, 3),
  KFENCE_ROW(0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0),
  KFENCE_ROW(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
  KFENCE_ROW(0, 0, 0, 0, 0, 3, 3, 3, 2, 3, 3),
  KFENCE_ROW(0, 0, 0, 0, 0, 3, 2, 3, 0, 3, 3),
  KFENCE_ROW(0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 0)
};

static FAR const char *const g_eval_variant[KFENCE_EVAL_VARIANTS] =
{
  "full", "minus-T", "minus-N", "minus-B", "minus-E", "minus-S"
};

static const int g_eval_weights[KFENCE_EVAL_VARIANTS][5] =
{
  KFENCE_ROW(20, 30, 20, 30, 20),
  KFENCE_ROW(0, 30, 20, 30, 20),
  KFENCE_ROW(20,  0, 20, 30, 20),
  KFENCE_ROW(20, 30,  0, 30, 20),
  KFENCE_ROW(20, 30, 20,  0, 20),
  KFENCE_ROW(20, 30, 20, 30,  0)
};

static FAR void *g_eval_ptr[KFENCE_EVAL_GROUPS][KFENCE_EVAL_MAXN];
static unsigned int g_eval_count[KFENCE_EVAL_GROUPS];
static volatile int g_eval_phase[2];

static int eval_fill(int group, unsigned int first,
                     unsigned int last, size_t size)
{
  unsigned int i;
  int ok = 1;

  for (i = first; i < last; i++)
    {
      g_eval_ptr[group][i] = g_eval_alloc[group](size);
      ok = ok && g_eval_ptr[group][i] != NULL;
    }

  return ok;
}

static int eval_adjust(int group, unsigned int target)
{
  int ok = 1;

  if (g_eval_count[group] < target)
    {
      size_t size = g_eval_size[group];

      if (group == 6 && g_eval_count[group] >= 10)
        {
          size = 320;
        }

      ok = eval_fill(group, g_eval_count[group], target, size);
    }
  else
    {
      unsigned int i;

      for (i = target; i < g_eval_count[group]; i++)
        {
          free(g_eval_ptr[group][i]);
          g_eval_ptr[group][i] = NULL;
        }
    }

  g_eval_count[group] = target;
  return ok;
}

static void eval_free_all(void)
{
  int group;
  unsigned int i;

  for (group = 0; group < KFENCE_EVAL_GROUPS; group++)
    {
      for (i = 0; i < KFENCE_EVAL_MAXN; i++)
        {
          free(g_eval_ptr[group][i]);
          g_eval_ptr[group][i] = NULL;
        }

      g_eval_count[group] = 0;
    }
}

static int eval_wait(FAR volatile int *phase, int target)
{
  int waited_ms = 0;

  while (*phase < target && waited_ms < 5000)
    {
      usleep(10000);
      waited_ms += 10;
    }

  return *phase >= target;
}

static int eval_handoff_child(int argc, FAR char *argv[])
{
  (void)argc;
  (void)argv;
  while (g_eval_phase[0] < 1)
    {
      usleep(10000);
    }

  eval_fill(3, 0, 10, 112);
  g_eval_count[3] = 10;
  g_eval_phase[0] = 2;
  return 0;
}

static int eval_exit_child(int argc, FAR char *argv[])
{
  (void)argc;
  (void)argv;
  while (g_eval_phase[1] < 1)
    {
      usleep(10000);
    }

  eval_fill(8, 0, 6, 192);
  g_eval_count[8] = 6;
  g_eval_phase[1] = 2;

  while (g_eval_phase[1] < 3)
    {
      usleep(10000);
    }

  eval_fill(8, 6, 12, 192);
  g_eval_count[8] = 12;
  g_eval_phase[1] = 4;
  return 0;
}

static void eval_permille(FAR char *buf, size_t len,
                          int num, int den)
{
  if (den == 0)
    {
      snprintf(buf, len, "na");
    }
  else
    {
      int v = (num * 1000 + den / 2) / den;

      snprintf(buf, len, "%d.%03d", v / 1000, v % 1000);
    }
}

/* Run one variant epoch; record scores/first-over, print the
 * per-group rows and the metrics line, return 1 when the
 * measured first-over scans match the pre-registered table
 * (and, for the full variant, every score matches too).
 */

/* The two child tasks allocate after observation starts. One passes
 * ownership to the parent and the other exits with a growing backlog.
 */

static int eval_run_variant(int variant)
{
  int scores[KFENCE_EVAL_GROUPS][KFENCE_EVAL_SCANS];
  int first_over[KFENCE_EVAL_GROUPS];
  int tp = 0;
  int fp = 0;
  int fn = 0;
  int tn = 0;
  int delay_sum = 0;
  int ok = 1;
  int group;
  int scan;
  int hand;
  int child;

  eval_free_all();
  g_eval_phase[0] = 0;
  g_eval_phase[1] = 0;
  for (group = 0; group < KFENCE_EVAL_GROUPS; group++)
    {
      first_over[group] = 0;
      for (scan = 0; scan < KFENCE_EVAL_SCANS; scan++)
        {
          scores[group][scan] = -999;
        }
    }

  hand = task_create("kfence-eval-hand", 100, 4096,
                     eval_handoff_child, NULL);
  if (hand < 0)
    {
      return 0;
    }

  child = task_create("kfence-eval-exit", 100, 4096,
                      eval_exit_child, NULL);
  if (child < 0 || mm_kfence_leak_try_start(-1) < 0)
    {
      task_delete(hand);
      if (child >= 0)
        {
          task_delete(child);
        }

      return 0;
    }

  for (group = 0; group < KFENCE_EVAL_GROUPS; group++)
    {
      if (group != 3 && group != 8)
        {
          ok = eval_adjust(group, g_eval_target[group][0]) && ok;
        }
    }

  g_eval_phase[0] = 1;
  g_eval_phase[1] = 1;
  ok = eval_wait(&g_eval_phase[0], 2) && ok;
  ok = eval_wait(&g_eval_phase[1], 2) && ok;
  usleep(300000);

  for (scan = 0; scan < KFENCE_EVAL_SCANS; scan++)
    {
      if (scan == 1)
        {
          usleep(2200000);
        }

      if (scan > 0)
        {
          unsigned int i;

          for (i = 6; i < 12; i++)
            {
              free(g_eval_ptr[0][i]);
              g_eval_ptr[0][i] = NULL;
            }

          ok = eval_fill(0, 6, 12, 64) && ok;
          for (group = 0; group < KFENCE_EVAL_GROUPS; group++)
            {
              if (group != 3 && group != 8)
                {
                  ok = eval_adjust(group,
                                   g_eval_target[group][scan]) && ok;
                }
            }

          if (scan == 1)
            {
              g_eval_phase[1] = 3;
              ok = eval_wait(&g_eval_phase[1], 4) && ok;
              usleep(300000);
            }
        }

      ok = mm_kfence_leak_scan() >= 0 && ok;
      for (group = 0; group < KFENCE_EVAL_GROUPS; group++)
        {
          unsigned int count = g_eval_target[group][scan];
          unsigned long long bytes =
            group == 6 ? g_eval_varsize_bytes[scan] :
            (unsigned long long)count * g_eval_size[group];
          unsigned int first_seq = 0;

          ok = holdout_group(count, bytes,
                             &scores[group][scan],
                             &first_seq) && ok;
          if (first_over[group] == 0 &&
              scores[group][scan] > 60)
            {
              first_over[group] = scan + 1;
            }
        }
    }

  ok = mm_kfence_leak_stop() == 0 && ok;
  eval_free_all();

  printf("KFENCE LEAK EVAL variant=%s weights=%d/%d/%d/%d/%d "
         "groups=%d legal=5 leak=6 scans=%d\n",
         g_eval_variant[variant],
         g_eval_weights[variant][0], g_eval_weights[variant][1],
         g_eval_weights[variant][2], g_eval_weights[variant][3],
         g_eval_weights[variant][4],
         KFENCE_EVAL_GROUPS, KFENCE_EVAL_SCANS);
  for (group = 0; group < KFENCE_EVAL_GROUPS; group++)
    {
      FAR const char *outcome;
      int warned = first_over[group] > 0;

      if (g_eval_class[group])
        {
          outcome = warned ? "TP" : "FN";
          if (warned)
            {
              tp++;
              delay_sum += first_over[group];
            }
          else
            {
              fn++;
            }
        }
      else
        {
          outcome = warned ? "FP" : "TN";
          if (warned)
            {
              fp++;
            }
          else
            {
              tn++;
            }
        }

      ok = ok &&
           first_over[group] ==
             g_eval_expect_first[variant][group];
      if (variant == 0)
        {
          for (scan = 0; scan < KFENCE_EVAL_SCANS; scan++)
            {
              ok = ok && scores[group][scan] ==
                     g_eval_base_scores[group][scan];
            }
        }

      printf("KFENCE LEAK EVAL %s %s class=%s "
             "scores=%d/%d/%d/%d first_over_scan=%d "
             "outcome=%s\n",
             g_eval_variant[variant], g_eval_name[group],
             g_eval_class[group] ? "leak" : "legal",
             scores[group][0], scores[group][1],
             scores[group][2], scores[group][3],
             first_over[group], outcome);
    }

  {
    char prec[16];
    char rec[16];
    char f1[16];
    char delay[16];

    eval_permille(prec, sizeof(prec), tp, tp + fp);
    eval_permille(rec, sizeof(rec), tp, tp + fn);
    eval_permille(f1, sizeof(f1), 2 * tp, 2 * tp + fp + fn);
    if (tp > 0)
      {
        int v = (delay_sum * 100 + tp / 2) / tp;

        snprintf(delay, sizeof(delay), "%d.%02d",
                 v / 100, v % 100);
      }
    else
      {
        snprintf(delay, sizeof(delay), "na");
      }

    printf("KFENCE LEAK EVAL %s TP=%d FP=%d FN=%d TN=%d "
           "precision=%s recall=%s f1=%s "
           "mean_first_over_scan=%s\n",
           g_eval_variant[variant], tp, fp, fn, tn,
           prec, rec, f1, delay);
  }

  return ok;
}

/* Restore the configured weights after the baseline and five ablations. */

static int kfence_leak_eval(int argc, FAR char *argv[])
{
  static const int defaults[5] =
  {
    20, 30, 20, 30, 20
  };

  int w[5];
  int variants = KFENCE_EVAL_VARIANTS;
  int ok = 1;
  int variant;
  int i;

  if (argc > 2)
    {
      if (strcmp(argv[2], "baseline") == 0)
        {
          variants = 1;
        }
      else
        {
          printf("usage: kfence leak-eval [baseline]\n");
          return 1;
        }
    }

  if (mm_kfence_leak_is_active() ||
      mm_kfence_leak_get_weights(w) != 1 ||
      memcmp(w, defaults, sizeof(w)) != 0 ||
      CONFIG_MM_KFENCE_LEAK_THRESHOLD != 60 ||
      CONFIG_MM_KFENCE_LEAK_AGE_MS != 2000 ||
      CONFIG_MM_KFENCE_SAMPLE_N != 1)
    {
      printf("KFENCE LEAK EVAL requires defaults and no active scan\n");
      return EXIT_FAILURE;
    }

  {
    int rej_neg = mm_kfence_leak_set_weights(-1, 30, 20,
                                              30, 20) == -EINVAL;
    int rej_big = mm_kfence_leak_set_weights(20, 30, 20,
                                              30, 101) == -EINVAL;
    int unchanged = mm_kfence_leak_get_weights(w) == 1;

    for (i = 0; i < 5; i++)
      {
        unchanged = unchanged && w[i] == defaults[i];
      }

    printf("KFENCE LEAK EVAL weight_guard reject_negative=%d "
           "reject_over100=%d unchanged=%d\n",
           rej_neg, rej_big, unchanged);
    ok = ok && rej_neg && rej_big && unchanged;
  }

  for (variant = 0; variant < variants; variant++)
    {
      ok = mm_kfence_leak_set_weights(
             g_eval_weights[variant][0],
             g_eval_weights[variant][1],
             g_eval_weights[variant][2],
             g_eval_weights[variant][3],
             g_eval_weights[variant][4]) == 1 && ok;
      if (!ok || !eval_run_variant(variant))
        {
          ok = 0;
          break;
        }
    }

  ok = mm_kfence_leak_set_weights(defaults[0], defaults[1],
                                  defaults[2], defaults[3],
                                  defaults[4]) == 1 && ok;
  ok = mm_kfence_leak_get_weights(w) == 1 && ok;
  for (i = 0; i < 5; i++)
    {
      ok = ok && w[i] == defaults[i];
    }

  printf("KFENCE LEAK EVAL DONE variants=%d "
         "weights_restored=%d/%d/%d/%d/%d verdict=%s\n",
         variants, w[0], w[1], w[2], w[3], w[4],
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

static long long kfence_all_elapsed_ms(FAR struct timespec *t0,
                                       FAR struct timespec *t1)
{
  return (long long)(t1->tv_sec - t0->tv_sec) * 1000 +
         (t1->tv_nsec - t0->tv_nsec) / 1000000;
}

#define KFENCE_ALL_MAX_ITEMS 40

static FAR const char *g_kfence_all_failed[KFENCE_ALL_MAX_ITEMS];
static int g_kfence_all_nfailed;

struct kfence_all_result_s
{
  FAR const char *name;
  int rc;
  long long elapsed_ms;
};

static struct kfence_all_result_s
  g_kfence_all_results[KFENCE_ALL_MAX_ITEMS];
static int g_kfence_all_nresults;

static void kfence_all_print_json(int quick, int round, int rounds,
                                  int pass, int total,
                                  long long total_ms)
{
  int i;

  printf("KFENCE ALL JSON {\"mode\":\"%s\",\"round\":%d,"
         "\"rounds\":%d,\"pass\":%d,\"total\":%d,"
         "\"verdict\":\"%s\",\"total_ms\":%lld,\"items\":[",
         quick ? "quick" : "full", round, rounds, pass, total,
         pass == total ? "PASS" : "FAIL", total_ms);
  for (i = 0; i < g_kfence_all_nresults; i++)
    {
      printf("%s{\"name\":\"%s\",\"rc\":%d,"
             "\"verdict\":\"%s\",\"elapsed_ms\":%lld}",
             i == 0 ? "" : ",",
             g_kfence_all_results[i].name,
             g_kfence_all_results[i].rc,
             g_kfence_all_results[i].rc == 0 ? "PASS" : "FAIL",
             g_kfence_all_results[i].elapsed_ms);
    }

  printf("],\"failed\":[");
  for (i = 0; i < g_kfence_all_nfailed; i++)
    {
      printf("%s\"%s\"", i == 0 ? "" : ",",
             g_kfence_all_failed[i]);
    }

  printf("]}\n");
}

static FAR const char *kfence_all_rerun_cmd(FAR const char *name)
{
  /* Items whose standalone command differs from the default
   * "kfence <name>" form (arguments or naming).
   */

  if (strcmp(name, "cases") == 0)
    {
      return "kfence cases";
    }

  if (strcmp(name, "inject10") == 0)
    {
      return "kfence inject 10";
    }

  if (strcmp(name, "phase") == 0)
    {
      return "kfence phase 10 10000";
    }

  if (strcmp(name, "phase100") == 0)
    {
      return "kfence phase 100 10000";
    }

  if (strcmp(name, "leak-auto") == 0)
    {
      return "kfence leak-auto 3 100";
    }

  if (strcmp(name, "conc12") == 0)
    {
      return "kfence conc 12";
    }

  if (strcmp(name, "perf") == 0)
    {
      return "kfence perf median";
    }

  if (strcmp(name, "soak") == 0)
    {
      return "kfence soak 3 6";
    }

  return NULL; /* default: kfence <name> */
}

static void kfence_all_print_rerun_hints(void)
{
  int i;

  if (g_kfence_all_nfailed == 0)
    {
      return;
    }

  printf("KFENCE ALL FAILED items=%d rerun each standalone "
         "to locate:\n", g_kfence_all_nfailed);
  for (i = 0; i < g_kfence_all_nfailed; i++)
    {
      FAR const char *name = g_kfence_all_failed[i];
      FAR const char *cmd = kfence_all_rerun_cmd(name);

      if (cmd != NULL)
        {
          printf("KFENCE ALL RERUN item=%s cmd=\"%s\"\n",
                 name, cmd);
        }
      else
        {
          printf("KFENCE ALL RERUN item=%s "
                 "cmd=\"kfence %s\"\n", name, name);
        }
    }

  printf("KFENCE ALL hint: if a standalone rerun passes, "
         "state from earlier items in the same boot is "
         "suspect; reboot and rerun kfence all, and "
         "check kfence stats counters\n");
}

static int kfence_all_item(FAR const char *name, int rc,
                           long long elapsed_ms,
                           FAR int *pass, FAR int *total)
{
  (*total)++;
  if (g_kfence_all_nresults < KFENCE_ALL_MAX_ITEMS)
    {
      g_kfence_all_results[g_kfence_all_nresults].name = name;
      g_kfence_all_results[g_kfence_all_nresults].rc = rc;
      g_kfence_all_results[g_kfence_all_nresults].elapsed_ms =
        elapsed_ms;
      g_kfence_all_nresults++;
    }

  if (rc == 0)
    {
      (*pass)++;
    }
  else if (g_kfence_all_nfailed < KFENCE_ALL_MAX_ITEMS)
    {
      g_kfence_all_failed[g_kfence_all_nfailed++] = name;
    }

  printf("KFENCE ALL item=%s rc=%d verdict=%s elapsed_ms=%lld\n",
         name, rc, rc == 0 ? "PASS" : "FAIL", elapsed_ms);
  return rc;
}

#define KFENCE_ALL_ITEM(name, expr, pass, total)                    \
  do                                                                \
    {                                                               \
      struct timespec kf_t0;                                        \
      struct timespec kf_t1;                                        \
      int kf_rc;                                                    \
      clock_gettime(CLOCK_MONOTONIC, &kf_t0);                       \
      kf_rc = (expr);                                               \
      clock_gettime(CLOCK_MONOTONIC, &kf_t1);                       \
      kfence_all_item(name, kf_rc,                                  \
                      kfence_all_elapsed_ms(&kf_t0, &kf_t1),        \
                      pass, total);                                 \
    }                                                               \
  while (0)

static int kfence_all_once(int quick, int round, int rounds, int json)
{
  int verbose;
  int pass = 0;
  int total = 0;
  struct timespec all_t0;
  struct timespec all_t1;

  if (!oom_config() || CONFIG_MM_KFENCE_MAX_TRACK != 1024 ||
      CONFIG_MM_KFENCE_LEAK_GROUPS_MAX != BENCH_SITES ||
      mm_kfence_leak_is_active() != 0)
    {
      printf("KFENCE ALL requires defaults, full tracking and idle scans\n");
      return EXIT_FAILURE;
    }

  verbose = mm_kfence_leak_set_verbose(0);
  if (verbose < 0)
    {
      return EXIT_FAILURE;
    }

  g_kfence_all_nfailed = 0;
  g_kfence_all_nresults = 0;
  printf("KFENCE ALL BEGIN mode=%s round=%d/%d\n",
         quick ? "quick" : "full", round, rounds);
  clock_gettime(CLOCK_MONOTONIC, &all_t0);

  KFENCE_ALL_ITEM("legal", kfence_legal(), &pass, &total);
  if (!quick)
    {
      KFENCE_ALL_ITEM("cases", kfence_cases(), &pass, &total);
    }

  KFENCE_ALL_ITEM("inject10", kfence_inject(10), &pass, &total);
  if (!quick)
    {
      KFENCE_ALL_ITEM("phase", kfence_phase(10, 10000), &pass, &total);
      KFENCE_ALL_ITEM("phase100", kfence_phase(100, 10000), &pass, &total);
    }

  KFENCE_ALL_ITEM("leak-demo", kfence_leak_demo(false), &pass, &total);
  if (!quick)
    {
      KFENCE_ALL_ITEM("leak-edemo", kfence_leak_demo(true), &pass, &total);
      KFENCE_ALL_ITEM("leak-gdemo", kfence_leak_gdemo(), &pass, &total);
      KFENCE_ALL_ITEM("leak-fdemo", kfence_leak_fdemo(), &pass, &total);
      KFENCE_ALL_ITEM("leak-sdemo", kfence_leak_sdemo(false), &pass, &total);
      KFENCE_ALL_ITEM("leak-pdemo", kfence_leak_task_demo(false),
                      &pass, &total);
      KFENCE_ALL_ITEM("leak-cdemo", kfence_leak_sdemo(true), &pass, &total);
      KFENCE_ALL_ITEM("leak-bdemo", kfence_leak_task_demo(true),
                      &pass, &total);
      KFENCE_ALL_ITEM("leak-rdemo", kfence_leak_rdemo(), &pass, &total);
      KFENCE_ALL_ITEM("leak-malign", kfence_leak_malign(), &pass, &total);
      KFENCE_ALL_ITEM("leak-trend", kfence_leak_trend(), &pass, &total);
      KFENCE_ALL_ITEM("leak-epoch", kfence_leak_epoch(), &pass, &total);
      KFENCE_ALL_ITEM("leak-big", kfence_leak_big(), &pass, &total);
      KFENCE_ALL_ITEM("leak-holdout", kfence_leak_holdout(), &pass, &total);
    }

  KFENCE_ALL_ITEM("leak-calib", kfence_leak_calib(), &pass, &total);
  if (!quick)
    {
      KFENCE_ALL_ITEM("leak-auto", kfence_leak_auto(3, 100, -1),
                      &pass, &total);
      KFENCE_ALL_ITEM("pressure", kfence_pressure(), &pass, &total);
      KFENCE_ALL_ITEM("conc", kfence_conc(CONC_TASKS), &pass, &total);
      KFENCE_ALL_ITEM("conc12", kfence_conc(12), &pass, &total);
      {
        struct timespec kf_t0;
        struct timespec kf_t1;

        clock_gettime(CLOCK_MONOTONIC, &kf_t0);
        kfence_leak_bench(false);
        clock_gettime(CLOCK_MONOTONIC, &kf_t1);
        printf("KFENCE ALL item=leak-bench verdict=INFO "
               "(not counted) elapsed_ms=%lld\n",
               kfence_all_elapsed_ms(&kf_t0, &kf_t1));
      }

      KFENCE_ALL_ITEM("leak-scanbench", kfence_leak_bench(true),
                      &pass, &total);
      KFENCE_ALL_ITEM("leak-offbench", kfence_leak_offbench(),
                      &pass, &total);
      KFENCE_ALL_ITEM("latency", kfence_latency(), &pass, &total);
      KFENCE_ALL_ITEM("perf", kfence_perf_median(), &pass, &total);
      KFENCE_ALL_ITEM("fuzz", kfence_fuzz(1, NULL), &pass, &total);
      KFENCE_ALL_ITEM("allocpath", kfence_allocpath(), &pass, &total);
      KFENCE_ALL_ITEM("soak", kfence_soak(3, 6), &pass, &total);
      KFENCE_ALL_ITEM("frag", kfence_frag(), &pass, &total);
    }

  KFENCE_ALL_ITEM("oom", kfence_oom(), &pass, &total);
  if (!quick)
    {
      KFENCE_ALL_ITEM("evict", kfence_evict(), &pass, &total);
    }

  KFENCE_ALL_ITEM("report", kfence_report(), &pass, &total);
  if (!quick)
    {
      KFENCE_ALL_ITEM("fields", kfence_fields(), &pass, &total);
    }

  if (mm_kfence_leak_set_verbose(verbose) < 0)
    {
      printf("KFENCE ALL failed to restore scan logging\n");
      return EXIT_FAILURE;
    }

  mm_kfence_stats();
  clock_gettime(CLOCK_MONOTONIC, &all_t1);
  printf("KFENCE ALL SUMMARY mode=%s round=%d/%d pass=%d/%d "
         "verdict=%s total_ms=%lld\n",
         quick ? "quick" : "full", round, rounds, pass, total,
         pass == total ? "PASS" : "FAIL",
         kfence_all_elapsed_ms(&all_t0, &all_t1));
  printf("KFENCE ALL note: run ostest separately in NSH\n");
  if (json)
    {
      kfence_all_print_json(quick, round, rounds, pass, total,
                            kfence_all_elapsed_ms(&all_t0,
                                                  &all_t1));
    }

  kfence_all_print_rerun_hints();
  return pass == total ? 0 : 1;
}

static int kfence_all(int argc, FAR char *argv[])
{
  int quick = 0;
  int json = 0;
  int rounds = 1;
  int pass_rounds = 0;
  int i;
  struct timespec rep_t0;
  struct timespec rep_t1;

  for (i = 2; i < argc; i++)
    {
      if (strcmp(argv[i], "quick") == 0)
        {
          quick = 1;
        }
      else if (strcmp(argv[i], "json") == 0)
        {
          json = 1;
        }
      else if (strcmp(argv[i], "repeat") == 0)
        {
          rounds = 3;
          if (i + 1 < argc && parse_number(argv[i + 1], 1, 5, &rounds))
            {
              i++;
            }
        }
      else
        {
          printf("usage: kfence all [quick] "
                 "[repeat [1..5]] [json]\n");
          return 1;
        }
    }

  if (rounds < 1 || rounds > 5)
    {
      printf("usage: kfence all [quick] "
             "[repeat [1..5]] [json]\n");
      return 1;
    }

  clock_gettime(CLOCK_MONOTONIC, &rep_t0);
  for (i = 1; i <= rounds; i++)
    {
      if (kfence_all_once(quick, i, rounds, json) == 0)
        {
          pass_rounds++;
        }
    }

  clock_gettime(CLOCK_MONOTONIC, &rep_t1);
  if (rounds > 1)
    {
      printf("KFENCE ALL REPEAT SUMMARY mode=%s rounds=%d "
             "pass_rounds=%d/%d verdict=%s total_ms=%lld\n",
             quick ? "quick" : "full", rounds,
             pass_rounds, rounds,
             pass_rounds == rounds ? "PASS" : "FAIL",
             kfence_all_elapsed_ms(&rep_t0, &rep_t1));
      if (json)
        {
          printf("KFENCE ALL REPEAT JSON {\"mode\":\"%s\","
                 "\"rounds\":%d,\"pass_rounds\":%d,"
                 "\"verdict\":\"%s\",\"total_ms\":%lld}\n",
                 quick ? "quick" : "full", rounds, pass_rounds,
                 pass_rounds == rounds ? "PASS" : "FAIL",
                 kfence_all_elapsed_ms(&rep_t0, &rep_t1));
        }
    }

  return pass_rounds == rounds ? 0 : 1;
}
#endif
#endif
#endif

#ifdef CONFIG_MM_KFENCE

/* Track the one surviving allocation.  A failed resize leaves the old
 * block live.  A successful resize transfers ownership to its result.
 */

static bool matrix_resize(size_t size, bool expect_fail, bool check,
                          FAR int *cleanups, FAR const char *name)
{
  FAR unsigned char *p = malloc(64);
  FAR unsigned char *q;
  bool success;
  bool valid;
  bool failed;

  if (p == NULL)
    {
      return false;
    }

  memset(p, 0x61, 64);
  q = realloc(p, size);
  failed = q == NULL;
  if (!failed)
    {
      p = q;
    }

  valid = fill_ok(p, 64);
  success = !failed && valid && check;
  free(p);
  (*cleanups)++;
  printf("KFENCE LEGALFAIL %s q_null=%d cleanups=%d case_reported=%s\n",
         name, failed, *cleanups, success ? "pass" : "fail");
  return failed == expect_fail && valid &&
         success == (!expect_fail && check);
}

static int kfence_legal_fail(void)
{
  unsigned int before = report_total();
  unsigned int delta;
  int cleanups = 0;
  bool ok;

  ok = matrix_resize((size_t)256 * 1024 * 1024, true, true, &cleanups,
                     "realloc-fail");
  ok = matrix_resize(4096, false, false, &cleanups, "check-fail") && ok;
  ok = matrix_resize(65, false, true, &cleanups, "success") && ok;
  ok = churn(128, 1) && ok;
  delta = report_total() - before;
  ok = ok && cleanups == 3 && delta == 0;
  printf("KFENCE LEGALFAIL DONE cleanups=%d reports_delta=%u verdict=%s\n",
         cleanups, delta, ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Repeat the normal soak with a new task count on each pass. */

static int kfence_soak_long(int rounds, int seconds)
{
  static const int cycle[] =
  {
    1, 3, 6, 9, 12
  };

  unsigned int initial;
  unsigned int tracked;
  unsigned int dropped;
  unsigned int sampled;
  unsigned int before = report_total();
  unsigned long long total = 0;
  int errors = 0;
  int r;

  if (!mm_kfence_perf_stats(&tracked, &dropped, &sampled, NULL, NULL))
    {
      return EXIT_FAILURE;
    }

  initial = tracked;
  printf("KFENCE SOAKLONG start rounds=%d seconds=%d "
         "tasks_cycle=1,3,6,9,12 (expect zero reports)\n", rounds, seconds);

  for (r = 0; r < rounds; r++)
    {
      unsigned int prev_tracked = tracked;
      unsigned int prev_dropped = dropped;
      unsigned int prev_sampled = sampled;
      unsigned int delta;
      unsigned long ops = 0;
      size_t qbytes = 0;
      int tasks = cycle[r % 5];
      int ret;
      int i;
      bool ok;

      ret = kfence_soak(seconds, tasks);
      for (i = 0; i < tasks; i++)
        {
          ops += g_soak_workers[i].ops;
        }

      total += ops;
      delta = report_total() - before;
      ok = mm_kfence_perf_stats(&tracked, &dropped, &sampled, NULL,
                                NULL) && mm_kfence_oom_stats(NULL, &qbytes);
      ok = ok && ret == 0 && ops > 0 && delta == 0 &&
           tracked >= prev_tracked && dropped >= prev_dropped &&
           sampled >= prev_sampled &&
           qbytes <= CONFIG_MM_KFENCE_QUARANTINE_BUDGET_BYTES;

      printf("KFENCE SOAKLONG round=%d/%d tasks=%d ops=%lu "
             "tracked_total=%u dropped=%u sampled_out=%u "
             "qbytes=%zu reports_delta=%u verdict=%s\n",
             r + 1, rounds, tasks, ops, tracked, dropped, sampled,
             qbytes, delta, ok ? "PASS" : "FAIL");
      if (!ok)
        {
          errors++;
          break;
        }
    }

  printf("KFENCE SOAKLONG SUMMARY rounds=%d seconds=%d total_ops=%llu "
         "tracked_delta=%u errors=%d verdict=%s\n",
         rounds, seconds, total, tracked - initial, errors,
         errors == 0 ? "PASS" : "FAIL");
  return errors == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

#ifdef CONFIG_MM_KFENCE_LEAK

/* Exercise bounded growth and reuse under the default scan policy. */

#define LM_CACHE_N    24
#define LM_WARM_N     16
#define LM_SAW_N      24
#define LM_BURST_N    64
#define LM_CHURN_N    16
#define LM_VAR_N      12
#define LM_SITES      16
#define LM_SITE_N     4
#define LM_BIG_N      4
#define LM_POOL_N     32
#define LM_MALIGN_N   12
#define LM_CS_N       12

static FAR void *g_lm_cache[LM_CACHE_N];
static FAR void *g_lm_warm[LM_WARM_N];
static FAR void *g_lm_saw[LM_SAW_N];
static FAR void *g_lm_burst[LM_BURST_N];
static FAR void *g_lm_churn[LM_CHURN_N];
static FAR void *g_lm_var[LM_VAR_N];
static FAR void *g_lm_sites[LM_SITES][LM_SITE_N];
static FAR void *g_lm_big[LM_BIG_N];
static FAR void *g_lm_pool[LM_POOL_N];
static FAR void *g_lm_malign[LM_MALIGN_N];
static FAR void *g_lm_calloc[LM_CS_N];
static FAR void *g_lm_strdup[LM_CS_N];

/* Distinct writes keep the allocation sites separate with optimization. */

#define LM_ALLOC_FN(name, size, marker) \
  static noinline_function FAR void *name(void) \
  { \
    FAR unsigned char *p = malloc(size); \
    if (p != NULL) \
      { \
        p[0] = marker; \
        p[1] = (marker) ^ 0x5a; \
      } \
    return p; \
  }

LM_ALLOC_FN(lm_cache_alloc, 256, 0x11)
LM_ALLOC_FN(lm_warm_alloc, 128, 0x22)
LM_ALLOC_FN(lm_saw_alloc, 96, 0x33)
LM_ALLOC_FN(lm_burst_alloc, 64, 0x44)
LM_ALLOC_FN(lm_churn_alloc, 160, 0x55)
LM_ALLOC_FN(lm_var_alloc, 64, 0x66)
LM_ALLOC_FN(lm_big_alloc, 32768, 0x77)
LM_ALLOC_FN(lm_pool_alloc, 48, 0x18)
LM_ALLOC_FN(lm_short_alloc, 48, 0x29)
LM_ALLOC_FN(lm_site0, 80, 0x80)
LM_ALLOC_FN(lm_site1, 80, 0x81)
LM_ALLOC_FN(lm_site2, 80, 0x82)
LM_ALLOC_FN(lm_site3, 80, 0x83)
LM_ALLOC_FN(lm_site4, 80, 0x84)
LM_ALLOC_FN(lm_site5, 80, 0x85)
LM_ALLOC_FN(lm_site6, 80, 0x86)
LM_ALLOC_FN(lm_site7, 80, 0x87)
LM_ALLOC_FN(lm_site8, 80, 0x88)
LM_ALLOC_FN(lm_site9, 80, 0x89)
LM_ALLOC_FN(lm_site10, 80, 0x8a)
LM_ALLOC_FN(lm_site11, 80, 0x8b)
LM_ALLOC_FN(lm_site12, 80, 0x8c)
LM_ALLOC_FN(lm_site13, 80, 0x8d)
LM_ALLOC_FN(lm_site14, 80, 0x8e)
LM_ALLOC_FN(lm_site15, 80, 0x8f)

#undef LM_ALLOC_FN

static FAR void *(* const g_lm_site_fns[LM_SITES])(void) =
{
  lm_site0, lm_site1, lm_site2, lm_site3,
  lm_site4, lm_site5, lm_site6, lm_site7,
  lm_site8, lm_site9, lm_site10, lm_site11,
  lm_site12, lm_site13, lm_site14, lm_site15
};

static noinline_function FAR void *lm_malign_alloc(void)
{
  FAR unsigned char *p = memalign(64, 192);

  if (p != NULL)
    {
      p[0] = 0x3a;
      p[1] = 0x3b;
    }

  return p;
}

static noinline_function FAR void *lm_calloc_alloc(void)
{
  FAR unsigned char *p = calloc(8, 32);

  if (p != NULL)
    {
      p[0] = 0x4a;
    }

  return p;
}

static noinline_function FAR void *lm_strdup_alloc(void)
{
  return strdup("kfence-legal-matrix-stable-string-0123456789");
}

static noinline_function FAR void *lm_var_realloc(FAR void *p, size_t n)
{
  FAR unsigned char *q = realloc(p, n);

  if (q != NULL)
    {
      q[0] = 0x66;
      q[1] = 0x3c;
    }

  return q;
}

static void lm_free_range(FAR void **arr, int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      free(arr[i]);
      arr[i] = NULL;
    }
}

static void lm_cleanup(void)
{
  int i;

  lm_free_range(g_lm_cache, 0, LM_CACHE_N);
  lm_free_range(g_lm_warm, 0, LM_WARM_N);
  lm_free_range(g_lm_saw, 0, LM_SAW_N);
  lm_free_range(g_lm_burst, 0, LM_BURST_N);
  lm_free_range(g_lm_churn, 0, LM_CHURN_N);
  lm_free_range(g_lm_var, 0, LM_VAR_N);
  lm_free_range(g_lm_big, 0, LM_BIG_N);
  lm_free_range(g_lm_pool, 0, LM_POOL_N);
  lm_free_range(g_lm_malign, 0, LM_MALIGN_N);
  lm_free_range(g_lm_calloc, 0, LM_CS_N);
  lm_free_range(g_lm_strdup, 0, LM_CS_N);

  for (i = 0; i < LM_SITES; i++)
    {
      lm_free_range(g_lm_sites[i], 0, LM_SITE_N);
    }
}

static bool lm_scan(int scan_no, FAR int *peak, FAR int *total)
{
  int warnings = mm_kfence_leak_scan();
  int max_score = 0;
  int groups = 0;
  int idx;

  for (idx = 0; ; idx++)
    {
      unsigned int count;
      unsigned long long bytes;
      int score;

      if (mm_kfence_leak_last_group(idx, NULL, &count,
                                    &bytes, &score,
                                    NULL, NULL) < 0)
        {
          break;
        }

      groups++;

      if (score > max_score)
        {
          max_score = score;
        }
    }

  printf("KFENCE LEGALMATRIX scan=%d groups=%d warnings=%d "
         "max_score=%d threshold=60 verdict=%s\n",
         scan_no, groups, warnings, max_score,
         (warnings == 0 && max_score <= 60 &&
          (scan_no == 5 || groups > 0)) ?
         "PASS" : "FAIL");
  if (warnings < 0 || (scan_no < 5 && groups == 0))
    {
      return false;
    }

  *peak = max_score > *peak ? max_score : *peak;
  *total += warnings;
  return true;
}

static bool lm_turnover(int phase)
{
  int i;

  for (i = 0; i < LM_CHURN_N / 2; i++)
    {
      int slot = (phase * (LM_CHURN_N / 2) + i) % LM_CHURN_N;

      free(g_lm_churn[slot]);
      g_lm_churn[slot] = lm_churn_alloc();
      if (g_lm_churn[slot] == NULL)
        {
          return false;
        }
    }

  for (i = 0; i < 200; i++)
    {
      FAR void *p = lm_short_alloc();

      if (p == NULL)
        {
          return false;
        }

      free(p);
    }

  return true;
}

static bool lm_resize(size_t size)
{
  int i;

  for (i = 0; i < LM_VAR_N; i++)
    {
      FAR void *tmp = lm_var_realloc(g_lm_var[i], size);

      if (tmp == NULL)
        {
          return false;
        }

      g_lm_var[i] = tmp;
    }

  return true;
}

static bool lm_fill(FAR void **arr, int n, FAR void *(*allocfn)(void))
{
  int i;

  for (i = 0; i < n; i++)
    {
      arr[i] = allocfn();
      if (arr[i] == NULL)
        {
          return false;
        }
    }

  return true;
}

static int kfence_legal_matrix(void)
{
  unsigned int before[NFAULTS];
  unsigned int after[NFAULTS];
  int total_warnings = 0;
  int peak_score = 0;
  int errors = 0;
  int verbose;
  int i;

  reports(before);
  if (CONFIG_MM_KFENCE_SAMPLE_N != 1 ||
      CONFIG_MM_KFENCE_LEAK_THRESHOLD != 60 ||
      mm_kfence_leak_try_start(-1) < 0)
    {
      printf("KFENCE LEGALMATRIX ABORT check sampling, threshold, epoch\n");
      return EXIT_FAILURE;
    }

  verbose = mm_kfence_leak_set_verbose(0);
  if (verbose < 0)
    {
      mm_kfence_leak_stop();
      return EXIT_FAILURE;
    }

  /* Populate the baseline, including a short allocation at each site. */

  if (!lm_fill(g_lm_cache, LM_CACHE_N, lm_cache_alloc) ||
      !lm_fill(g_lm_warm, 4, lm_warm_alloc) ||
      !lm_fill(g_lm_saw, 8, lm_saw_alloc) ||
      !lm_fill(g_lm_burst, LM_BURST_N, lm_burst_alloc) ||
      !lm_fill(g_lm_churn, LM_CHURN_N, lm_churn_alloc) ||
      !lm_fill(g_lm_var, LM_VAR_N, lm_var_alloc) ||
      !lm_fill(g_lm_big, LM_BIG_N, lm_big_alloc) ||
      !lm_fill(g_lm_pool, LM_POOL_N, lm_pool_alloc) ||
      !lm_fill(g_lm_malign, LM_MALIGN_N, lm_malign_alloc) ||
      !lm_fill(g_lm_calloc, LM_CS_N, lm_calloc_alloc) ||
      !lm_fill(g_lm_strdup, LM_CS_N, lm_strdup_alloc))
    {
      goto abort;
    }

  for (i = 0; i < LM_SITES; i++)
    {
      if (!lm_fill(g_lm_sites[i], LM_SITE_N, g_lm_site_fns[i]))
        {
          goto abort;
        }
    }

  printf("KFENCE LEGALMATRIX start shapes=12 scans=5 "
         "(expect warnings=0 max_score<=60)\n");
  if (!lm_scan(1, &peak_score, &total_warnings))
    {
      goto abort;
    }

  /* Age the baseline past the 2 s age feature, then the
   * first mutation interval: warmup grows, sawtooth grows,
   * burst released, varsize grows by realloc, churn turns
   * over half its ring, short-lived traffic in between.
   */

  usleep(2200000);

  if (!lm_fill(&g_lm_warm[4], LM_WARM_N - 4, lm_warm_alloc) ||
      !lm_fill(&g_lm_saw[8], LM_SAW_N - 8, lm_saw_alloc))
    {
      goto abort;
    }

  lm_free_range(g_lm_burst, 0, LM_BURST_N);
  if (!lm_turnover(0) || !lm_resize(512))
    {
      goto abort;
    }

  if (!lm_scan(2, &peak_score, &total_warnings))
    {
      goto abort;
    }

  /* Second interval: warmup stable, sawtooth falls back,
   * pool releases half, churn turns over the other half.
   */

  lm_free_range(g_lm_saw, 8, LM_SAW_N);
  lm_free_range(g_lm_pool, LM_POOL_N / 2, LM_POOL_N);
  if (!lm_turnover(1))
    {
      goto abort;
    }

  if (!lm_scan(3, &peak_score, &total_warnings))
    {
      goto abort;
    }

  /* Third interval: sawtooth grows again (isolated growth
   * interval -- streak must not reach 2), pool empties,
   * varsize shrinks back.
   */

  if (!lm_fill(&g_lm_saw[8], LM_SAW_N - 8, lm_saw_alloc))
    {
      goto abort;
    }

  lm_free_range(g_lm_pool, 0, LM_POOL_N / 2);
  if (!lm_turnover(2) || !lm_resize(64))
    {
      goto abort;
    }

  if (!lm_scan(4, &peak_score, &total_warnings))
    {
      goto abort;
    }

  /* Cleanup inside the epoch, final scan on empty shapes. */

  lm_cleanup();
  if (!lm_scan(5, &peak_score, &total_warnings))
    {
      goto abort;
    }

  mm_kfence_leak_stop();
  mm_kfence_leak_set_verbose(verbose);

  fuzz_flush_quarantine();
  reports(after);

  if (total_warnings != 0 || peak_score > 60 ||
      memcmp(before, after, sizeof(before)) != 0)
    {
      errors++;
    }

  printf("KFENCE LEGALMATRIX SUMMARY shapes=12 scans=5 "
         "warnings=%d peak_score=%d threshold=60 "
         "overflow_delta=%u uaf_delta=%u "
         "doublefree_delta=%u verdict=%s\n",
         total_warnings, peak_score,
         after[OVERFLOW] - before[OVERFLOW], after[UAF] - before[UAF],
         after[DOUBLE_FREE] - before[DOUBLE_FREE],
         errors == 0 ? "PASS" : "FAIL");
  return errors == 0 ? EXIT_SUCCESS : EXIT_FAILURE;

abort:
  lm_cleanup();
  mm_kfence_leak_stop();
  mm_kfence_leak_set_verbose(verbose);
  printf("KFENCE LEGALMATRIX ABORT incomplete workload\n");
  return EXIT_FAILURE;
}

static int g_bm_pass;
static int g_bm_total;

static void bm_case(FAR const char *name, int ok)
{
  g_bm_total++;
  if (ok)
    {
      g_bm_pass++;
    }

  printf("KFENCE BRANCHMATRIX %s %s\n", name,
         ok ? "PASS" : "FAIL");
}

static noinline_function FAR void *bm_realloc(FAR void *p, size_t n)
{
  return realloc(p, n);
}

static noinline_function FAR void *bm_grow_alloc(size_t n)
{
  FAR unsigned char *p = malloc(n);

  if (p != NULL)
    {
      p[0] = 0x5b;
      p[n - 1] = 0x5c;
    }

  return p;
}

static int kfence_branch_matrix(void)
{
  unsigned int ov0;
  unsigned int uaf0;
  unsigned int df0;
  unsigned int ov1;
  unsigned int uaf1;
  unsigned int df1;
  unsigned int ov2;
  unsigned int uaf2;
  unsigned int df2;
  int prev_override;
  int prev_verbose;
  int orig_w[5];
  int w[5];
  int i;
  int ok;
  FAR unsigned char *p;
  FAR unsigned char *q;

  if (!oom_config() || CONFIG_MM_KFENCE_LEAK_THRESHOLD != 60 ||
      mm_kfence_leak_is_active() != 0 ||
      !mm_kfence_counters(NULL, &ov0, &uaf0, &df0) ||
      mm_kfence_leak_get_weights(orig_w) != 1)
    {
      printf("KFENCE BRANCHMATRIX ABORT check config and epoch\n");
      return EXIT_FAILURE;
    }

  prev_verbose = mm_kfence_leak_set_verbose(0);
  if (prev_verbose < 0)
    {
      return EXIT_FAILURE;
    }

  g_bm_pass = 0;
  g_bm_total = 0;
  prev_override = mm_kfence_perf_set_sample_override(1);
  printf("KFENCE BRANCHMATRIX start (expect legal delta=0, "
         "positive overflow=1 uaf=2 doublefree=1)\n");

  /* Allocation sizes. */

  p = malloc(0);
  q = malloc(0);

  /* NULL or a unique tracked pointer are both legal; two
   * live zero-size allocations must not alias.
   */

  ok = (p == NULL || mm_kfence_is_tracked(p)) &&
       (q == NULL || mm_kfence_is_tracked(q)) &&
       (p == NULL || q == NULL || p != q);
  bm_case("malloc-zero", ok);
  free(p);
  free(q);

  {
    unsigned int fov;
    unsigned int fuaf;
    unsigned int fdf;

    mm_kfence_counters(NULL, &fov, &fuaf, &fdf);
    free(NULL);
    p = malloc(64);
    ok = p != NULL && mm_kfence_is_tracked(p);
    if (p != NULL)
      {
        p[0] = 0x60;
        free(p);
      }

    mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
    ok = ok && ov1 == fov && uaf1 == fuaf && df1 == fdf;
    bm_case("free-null", ok);
  }

  {
    static const size_t sizes[] =
    {
      1, 16, 16383, 16384, 16385, 32768
    };

    size_t j;

    ok = 1;
    for (j = 0; j < sizeof(sizes) / sizeof(sizes[0]); j++)
      {
        p = malloc(sizes[j]);
        if (p == NULL)
          {
            ok = 0;
            break;
          }

        p[0] = 0x61;
        p[sizes[j] - 1] = 0x62;
        if (mm_kfence_is_tracked(p) && malloc_size(p) != sizes[j])
          {
            ok = 0;
          }

        free(p);
      }

    bm_case("malloc-size-edges", ok);
  }

  p = malloc((size_t)256 * 1024 * 1024);
  bm_case("malloc-huge-fails", p == NULL);
  free(p);

  {
    volatile size_t huge = (size_t)-1 - 16;

    p = malloc(huge);
    bm_case("malloc-overflow-size-fails", p == NULL);
    free(p);
  }

  p = calloc(0, 32);
  q = calloc(32, 0);
  ok = (p == NULL || mm_kfence_is_tracked(p)) &&
       (q == NULL || mm_kfence_is_tracked(q)) &&
       (p == NULL || q == NULL || p != q);
  bm_case("calloc-zero-sides", ok);
  free(p);
  free(q);

  {
    volatile size_t huge_n = (size_t)-1 / 4 + 1;

    p = calloc(huge_n, 4);
    bm_case("calloc-overflow-fails", p == NULL);
    free(p);
  }

  p = calloc(16, 16);
  ok = p != NULL;
  if (ok)
    {
      for (i = 0; i < 256; i++)
        {
          if (p[i] != 0)
            {
              ok = 0;
            }
        }
    }

  bm_case("calloc-zero-filled", ok);
  free(p);

  {
    FAR char *empty = strdup("");
    FAR char *zero = strndup("branch-matrix", 0);
    FAR char *shortstr;

    ok = empty != NULL && empty[0] == '\0' &&
         zero != NULL && zero[0] == '\0';
    bm_case("strdup-empty-strndup-zero", ok);
    free(empty);
    free(zero);
    shortstr = strndup("branch-matrix", 6);
    ok = shortstr != NULL && strcmp(shortstr, "branch") == 0;
    bm_case("strndup-truncates", ok);
    free(shortstr);
  }

  /* Memalign edges. */

  {
    static const size_t aligns[] =
    {
      1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 4096
    };

    size_t j;

    ok = 1;
    for (j = 0; j < sizeof(aligns) / sizeof(aligns[0]); j++)
      {
        p = memalign(aligns[j], 100);
        if (p == NULL || (uintptr_t)p % aligns[j] != 0)
          {
            ok = 0;
          }

        if (p != NULL)
          {
            memset(p, 0x63, 100);
            free(p);
          }
      }

    bm_case("memalign-alignments", ok);
  }

  p = memalign(3, 64);
  bm_case("memalign-non-pow2-fails", p == NULL);
  free(p);
  p = memalign((size_t)-1 / 2, 64);
  bm_case("memalign-huge-align-fails", p == NULL);
  free(p);
  p = memalign(64, 0);
  ok = p == NULL ||
       ((uintptr_t)p % 64 == 0 && mm_kfence_is_tracked(p));
  bm_case("memalign-zero-size", ok);
  free(p);
  p = memalign(64, 16385);
  ok = p != NULL && (uintptr_t)p % 64 == 0;
  if (p != NULL)
    {
      p[0] = 0x64;
      p[16384] = 0x65;
      free(p);
    }

  bm_case("memalign-big-size", ok);
  p = memalign(64, (size_t)256 * 1024 * 1024);
  bm_case("memalign-huge-size-fails", p == NULL);
  free(p);

  /* Realloc edges. */

  p = bm_realloc(NULL, 0);

  /* No byte write here: a tracked zero-size block's canary
   * sits at offset 0, so writing p[0] is a real overflow
   * report (measured), not a legal touch.
   */

  ok = p == NULL || mm_kfence_is_tracked(p);
  bm_case("realloc-null-zero", ok);
  free(p);

  p = malloc(64);
  ok = p != NULL;
  if (ok)
    {
      memset(p, 0x66, 64);
      q = bm_realloc(p, 64);           /* same size */
      ok = q != NULL && pressure_check(q, 64, 0x66);
      p = q != NULL ? q : p;
      q = bm_realloc(p, 1);            /* shrink to minimum */
      ok = ok && q != NULL && q[0] == 0x66;
      p = q != NULL ? q : p;
      q = bm_realloc(p, 16385);        /* grow past quarantine cap */
      ok = ok && q != NULL;
      p = q != NULL ? q : p;
      if (q != NULL)
        {
          p[16384] = 0x67;
        }

      q = bm_realloc(p, (size_t)256 * 1024 * 1024);
      ok = ok && q == NULL;
      free(q != NULL ? q : p);
    }

  bm_case("realloc-same-shrink-grow-fail", ok);

  /* Untracked lifecycle: bypass-allocated block reallocs and
   * frees through the untracked sides.
   */

  mm_kfence_perf_set_sample_override(-1);
  p = malloc(64);
  ok = p != NULL && !mm_kfence_is_tracked(p);
  if (p != NULL)
    {
      memset(p, 0x68, 64);
      q = bm_realloc(p, 512);
      ok = ok && q != NULL && pressure_check(q, 64, 0x68);
      p = q != NULL ? q : p;
      q = bm_realloc(p, 32);
      ok = ok && q != NULL;
      p = q != NULL ? q : p;
      free(p);
    }

  bm_case("realloc-untracked", ok);
  mm_kfence_perf_set_sample_override(1);

  /* Sampling decisions. */

  mm_kfence_perf_set_sample_override(-1);
  p = malloc(64);
  ok = p != NULL && !mm_kfence_is_tracked(p) &&
       mm_kfence_perf_decide_once() == 0;
  free(p);
  bm_case("sample-bypass", ok);

  mm_kfence_perf_set_sample_override(1);
  p = malloc(64);
  ok = p != NULL && mm_kfence_is_tracked(p) &&
       mm_kfence_perf_decide_once() == 1;
  free(p);
  bm_case("sample-full", ok);

  /* Align to a whole sample block before counting decisions. */

  mm_kfence_perf_set_sample_override(2);

  {
    int hits = 0;

    if (mm_kfence_sample_tick() % 2 != 0)
      {
        mm_kfence_perf_decide_once();
      }

    for (i = 0; i < 200; i++)
      {
        hits += mm_kfence_perf_decide_once();
      }

    printf("KFENCE BRANCHMATRIX sample-cadence2 hits=%d/200\n",
           hits);
    bm_case("sample-cadence2", hits == 100);
  }

  /* A large interval bypasses the cached sampling position. */

  mm_kfence_perf_set_sample_override(100000);

  {
    int hits = 0;
    unsigned int tick;
    unsigned int expect;

    for (i = 0; i < 100000 && mm_kfence_sample_tick() % 100000; i++)
      {
        mm_kfence_perf_decide_once();
      }

    tick = mm_kfence_sample_tick();
    expect = mm_kfence_sample_offset(tick / 100000, 100000) < 10
             ? 1 : 0;
    for (i = 0; i < 10; i++)
      {
        hits += mm_kfence_perf_decide_once();
      }

    bm_case("sample-cadence-cache-skip",
            tick % 100000 == 0 && hits == (int)expect);
  }

  mm_kfence_perf_set_sample_override(1);
  ok = mm_kfence_sample_offset(7, 1) == 0 &&
       mm_kfence_sample_offset(7, 2) < 2 &&
       mm_kfence_sample_offset(123, 1000) < 1000 &&
       mm_kfence_sample_offset(123, 1000) ==
         mm_kfence_sample_offset(123, 1000) &&
       mm_kfence_sample_offset(9, 100000) < 100000;
  bm_case("sample-offset-rule", ok);

  /* Fill the quarantine at full tracking, then retry one sparse request.
   * Retry must reuse the sampling decision of the initial allocation.
   */

  {
    FAR void *qblk[OOM_BLOCKS];
    FAR void *big = NULL;
    FAR void *retry = NULL;
    struct mallinfo mi;
    unsigned int drained0 = 0;
    unsigned int drained1 = 0;
    unsigned int tick0;
    unsigned int tick1;
    int filled = 1;

    memset(qblk, 0, sizeof(qblk));
    mm_kfence_perf_set_sample_override(1);
    for (i = 0; i < OOM_BLOCKS; i++)
      {
        qblk[i] = malloc(OOM_SIZE);
        if (qblk[i] == NULL || !mm_kfence_is_tracked(qblk[i]))
          {
            filled = 0;
            break;
          }

        memset(qblk[i], 0x40 + i, OOM_SIZE);
      }

    for (i = 0; i < OOM_BLOCKS; i++)
      {
        if (qblk[i] != NULL)
          {
            free(qblk[i]);
          }
      }

    mi = mallinfo();
    ok = filled && mi.mxordblk >= 1024 * 1024;
    if (ok)
      {
        big = malloc((size_t)mi.mxordblk - 256 * 1024);
        ok = big != NULL;
      }

    if (ok)
      {
        memset(big, 0x5a, 4096);
        mm_kfence_oom_stats(&drained0, NULL);
        mm_kfence_perf_set_sample_override(1000);
        tick0 = mm_kfence_sample_tick();
        retry = malloc(OOM_RETRY);
        tick1 = mm_kfence_sample_tick();
        mm_kfence_oom_stats(&drained1, NULL);
        printf("KFENCE BRANCHMATRIX oom-retry tick_delta=%u "
               "drained_delta=%u retry=%s\n",
               tick1 - tick0, drained1 - drained0,
               retry != NULL ? "ok" : "null");
        ok = retry != NULL && drained1 > drained0 &&
             tick1 - tick0 == 1;
      }

    free(retry);
    free(big);
    mm_kfence_perf_set_sample_override(1);
    bm_case("sample-oom-retry-single-tick", ok);
  }

  /* Weight limits and restoration. */

  bm_case("weights-get-null", mm_kfence_leak_get_weights(NULL) == -EINVAL);
  ok = mm_kfence_leak_get_weights(w) == 1 &&
       w[0] == orig_w[0] && w[4] == orig_w[4];
  bm_case("weights-get", ok);
  ok = mm_kfence_leak_set_weights(-1, 30, 20, 30, 20) == -EINVAL &&
       mm_kfence_leak_set_weights(20, 101, 20, 30, 20) == -EINVAL &&
       mm_kfence_leak_set_weights(20, 30, -1, 30, 20) == -EINVAL &&
       mm_kfence_leak_set_weights(20, 30, 20, 101, 20) == -EINVAL &&
       mm_kfence_leak_set_weights(20, 30, 20, 30, -1) == -EINVAL;
  mm_kfence_leak_get_weights(w);
  ok = ok && w[0] == orig_w[0] && w[1] == orig_w[1] &&
       w[2] == orig_w[2] && w[3] == orig_w[3] &&
       w[4] == orig_w[4];
  bm_case("weights-invalid-rejected-unchanged", ok);
  ok = mm_kfence_leak_set_weights(0, 0, 0, 0, 0) == 1 &&
       mm_kfence_leak_get_weights(w) == 1 &&
       w[0] == 0 && w[1] == 0 && w[2] == 0 && w[3] == 0 &&
       w[4] == 0 &&
       mm_kfence_leak_set_weights(100, 100, 100, 100, 100) == 1 &&
       mm_kfence_leak_get_weights(w) == 1 &&
       w[0] == 100 && w[1] == 100 && w[2] == 100 &&
       w[3] == 100 && w[4] == 100 &&
       mm_kfence_leak_set_weights(orig_w[0], orig_w[1], orig_w[2],
                                  orig_w[3], orig_w[4]) == 1 &&
       mm_kfence_leak_get_weights(w) == 1 &&
       w[0] == orig_w[0] && w[1] == orig_w[1] &&
       w[2] == orig_w[2] && w[3] == orig_w[3] &&
       w[4] == orig_w[4];
  bm_case("weights-boundaries-restored", ok);

  /* Inactive scan, log level and task filter. */

  mm_kfence_leak_stop();
  bm_case("leak-scan-inactive",
          mm_kfence_leak_is_active() == 0 &&
          mm_kfence_leak_scan() == -ENOENT);

  {
    int prev_v = mm_kfence_leak_set_verbose(1);
    int back_v = mm_kfence_leak_set_verbose(0);

    bm_case("leak-verbose-toggle", back_v == 1 &&
            mm_kfence_leak_set_verbose(prev_v) == 0);
  }

  /* Large objects are counted before applying the PID filter. */

  mm_kfence_leak_start(999999);
  p = malloc(64);
  q = malloc(32768);
  if (p != NULL && q != NULL)
    {
      /* Touch both blocks: an unused malloc/free pair is
       * elided at O2 and the epoch would see nothing.
       */

      p[0] = 0x6d;
      q[0] = 0x6e;
      q[32767] = 0x6f;
    }

  ok = p != NULL && q != NULL && p[0] == 0x6d &&
       q[32767] == 0x6f &&
       mm_kfence_leak_is_active() == 1 &&
       mm_kfence_leak_scan() == 0;

  {
    int big_n = -1;
    unsigned long long big_b = 0;

    mm_kfence_leak_last_big(&big_n, &big_b);
    ok = ok && big_n == 1 && big_b == 32768;
    ok = ok && mm_kfence_leak_last_group(0, NULL, NULL, NULL,
                                         NULL, NULL, NULL) == -EINVAL;
    ok = ok && mm_kfence_leak_last_group(-1, NULL, NULL, NULL,
                                         NULL, NULL, NULL) == -EINVAL;
  }

  bm_case("leak-pid-exclude-big-hint", ok);
  free(p);
  free(q);
  mm_kfence_leak_stop();

  /* Grow twice in the same epoch to test repeat suppression. */

  {
    FAR void *grow[24];
    int warn1;
    int warn2;
    int suppressed;

    mm_kfence_leak_set_verbose(0);
    mm_kfence_leak_start((int)getpid());
    for (i = 0; i < 4; i++)
      {
        grow[i] = bm_grow_alloc(64);
      }

    ok = mm_kfence_leak_scan() == 0;
    usleep(2200000);
    for (i = 4; i < 16; i++)
      {
        grow[i] = bm_grow_alloc(256);
      }

    warn1 = mm_kfence_leak_scan();

    {
      int pid = -1;
      unsigned int count = 0;
      unsigned long long bytes = 0;
      int score = 0;
      int feats = 0;
      unsigned int first_over = 0;
      int groups = mm_kfence_leak_last_group(0, &pid, &count,
                                             &bytes, &score,
                                             &feats, &first_over);

      ok = ok && groups >= 1 && pid == (int)getpid() &&
           count == 16 && bytes == 3328 && score > 60 && feats != 0 &&
           first_over == 2;
      ok = ok && mm_kfence_leak_last_group(9999, NULL, NULL,
                                           NULL, NULL, NULL,
                                           NULL) == -EINVAL;
    }

    for (i = 16; i < 24; i++)
      {
        grow[i] = bm_grow_alloc(256);
        ok = ok && grow[i] != NULL;
      }

    warn2 = mm_kfence_leak_scan();
    suppressed = mm_kfence_leak_last_suppressed();
    printf("KFENCE BRANCHMATRIX leak-warn warn1=%d warn2=%d "
           "suppressed=%d\n", warn1, warn2, suppressed);
    bm_case("leak-warn-group-readback", ok && warn1 >= 1);
    bm_case("leak-warn-suppressed-repeat",
            ok && warn2 >= 1 && suppressed >= 1);
    for (i = 0; i < 24; i++)
      {
        free(grow[i]);
      }

    mm_kfence_leak_stop();
  }

  /* Optional outputs and report snapshots. */

  {
    unsigned int a = 0;
    unsigned int b = 0;
    unsigned int c = 0;
    unsigned int d = 0;
    size_t qb = 0;
    int e = 0;
    int f = 0;
    int g = 0;
    int h = 0;

    ok = mm_kfence_counters(NULL, NULL, NULL, NULL) == 1 &&
         mm_kfence_counters(&a, NULL, NULL, NULL) == 1 &&
         mm_kfence_table_stats(NULL, NULL, NULL) == 1 &&
         mm_kfence_table_stats(&a, &b, &c) == 1 &&
         mm_kfence_oom_stats(NULL, NULL) == 1 &&
         mm_kfence_oom_stats(&a, &qb) == 1 &&
         mm_kfence_realloc_stats(NULL, NULL, NULL, NULL) == 1 &&
         mm_kfence_realloc_stats(&a, &b, &c, &d) == 1 &&
         mm_kfence_perf_stats(NULL, NULL, NULL, NULL, NULL) == 1 &&
         mm_kfence_perf_stats(&a, &b, &c, &e, &f) == 1 &&
         mm_kfence_leak_scan_stats(NULL, NULL, NULL, NULL) == 1 &&
         mm_kfence_leak_scan_stats(&e, &f, &g, &h) == 1 &&
         mm_kfence_leak_last_big(NULL, NULL) == 1 &&
         mm_kfence_realloc_stats(&a, NULL, NULL, NULL) == 1;
    bm_case("introspect-null-outputs", ok);
  }

  {
    char stackbuf[32];
    struct mm_kfence_last_s last;
    unsigned int seq;
    int ret;

    p = malloc(64);
    ok = p != NULL && mm_kfence_is_tracked(p) &&
         !mm_kfence_is_tracked(NULL) &&
         !mm_kfence_is_tracked(stackbuf) &&
         mm_kfence_perf_probe_absent_once(NULL) == 1 &&
         mm_kfence_perf_probe_absent_once(p) == 0 &&
         mm_kfence_perf_counter_once() == 1 &&
         mm_kfence_perf_capture_bt_once() >= 0;
    free(p);
    bm_case("introspect-tracked-probe", ok);

    /* A snapshot may be absent on the first call after boot. */

    seq = mm_kfence_report_seq();
    ret = mm_kfence_report_last(&last);
    ok = (ret == 0 || (ret == 1 && last.seq == seq)) &&
         mm_kfence_report_last(NULL) == -EINVAL &&
         mm_kfence_report_match(NULL, 1, seq) == 0 &&
         mm_kfence_report_match(stackbuf, 99, seq) == 0 &&
         mm_kfence_report_match(stackbuf, 1, seq + 1) == -EOVERFLOW;
    bm_case("introspect-report-args", ok);
  }

  {
    unsigned int tov;
    unsigned int tuaf;
    unsigned int tdf;

    mm_kfence_counters(NULL, &tov, &tuaf, &tdf);
    mm_kfence_stats();
    mm_kfence_objects();
    mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
    bm_case("introspect-stats-objects",
            ov1 == tov && uaf1 == tuaf && df1 == tdf);
  }

  /* Include delayed reports in the legal workload delta. */

  fuzz_flush_quarantine();
  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
  bm_case("legal-zero-report-delta",
          ov1 == ov0 && uaf1 == uaf0 && df1 == df0);

  /* Reuse the same positive controls and report accounting as inject. */

  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
  p = malloc(32);
  ok = p != NULL && mm_kfence_is_tracked(p);
  if (ok)
    {
      memset(p, 0x69, 32);
      test_write(p, 32);
    }

  free(p);
  bm_case("positive-overflow-canary", ok);
  bm_case("positive-uaf-exact-region", kfence_report() == EXIT_SUCCESS);

  p = malloc(64);
  ok = p != NULL && mm_kfence_is_tracked(p);
  if (ok)
    {
      memset(p, 0x6c, 64);
      test_release(p);
    }

  test_release(p);
  bm_case("positive-doublefree", ok);

  fuzz_flush_quarantine();
  fuzz_flush_quarantine();
  mm_kfence_counters(NULL, &ov2, &uaf2, &df2);
  ok = ov2 - ov1 == 1 && uaf2 - uaf1 == 2 && df2 - df1 == 1;
  printf("KFENCE BRANCHMATRIX positive-delta overflow=%u "
         "uaf=%u doublefree=%u (expect 1/2/1)\n",
         ov2 - ov1, uaf2 - uaf1, df2 - df1);
  bm_case("positive-exact-deltas", ok);

  mm_kfence_perf_set_sample_override(prev_override);
  ok = mm_kfence_leak_set_verbose(prev_verbose) >= 0;
  ok = mm_kfence_leak_set_weights(orig_w[0], orig_w[1], orig_w[2],
                                  orig_w[3], orig_w[4]) == 1 && ok;
  ok = ok && g_bm_total == 43 && g_bm_pass == g_bm_total;
  printf("KFENCE BRANCHMATRIX SUMMARY pass=%d/%d verdict=%s\n",
         g_bm_pass, g_bm_total,
         ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

#endif /* CONFIG_MM_KFENCE_LEAK */
#endif /* CONFIG_MM_KFENCE */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
#ifdef CONFIG_MM_KFENCE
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

  int seconds = 10;
  int workers = 6;
#endif

#ifdef CONFIG_MM_KFENCE
  if (argc == 2 && strcmp(argv[1], "legal-fail") == 0)
    {
      return kfence_legal_fail();
    }

  if (argc >= 2 && argc <= 4 && strcmp(argv[1], "soak-long") == 0)
    {
      int rounds = 6;
      int duration = 5;

      if ((argc > 2 && !parse_number(argv[2], 1, 60, &rounds)) ||
          (argc > 3 && !parse_number(argv[3], 1, 600, &duration)))
        {
          return EXIT_FAILURE;
        }

      return kfence_soak_long(rounds, duration);
    }

#ifdef CONFIG_MM_KFENCE_LEAK
  if (argc == 2 && strcmp(argv[1], "legal-matrix") == 0)
    {
      return kfence_legal_matrix();
    }

  if (argc == 2 && strcmp(argv[1], "branch-matrix") == 0)
    {
      return kfence_branch_matrix();
    }
#endif
#endif

#ifdef CONFIG_MM_KFENCE_LEAK
  if (argc >= 2)
    {
      int status = kfence_review_command(argc, argv);

      if (status == -ENODATA)
        {
          return kfence_leak_demo(false);
        }

      if (status != -ENOENT)
        {
          return status;
        }
    }
#endif

  if (argc == 2 && strcmp(argv[1], "help") == 0)
    {
      return kfence_help();
    }

  if (argc == 2 && strcmp(argv[1], "version") == 0)
    {
      return kfence_version();
    }

  if (argc == 2 && strcmp(argv[1], "bench") == 0)
    {
      return kfence_bench();
    }

  if (argc == 2 && strcmp(argv[1], "perf") == 0)
    {
      return kfence_perf();
    }

  if (argc == 3 && strcmp(argv[1], "perf") == 0 &&
      strcmp(argv[2], "median") == 0)
    {
      return kfence_perf_median();
    }

#ifdef CONFIG_MM_KFENCE
  if (argc == 3 && strcmp(argv[1], "perf") == 0 &&
      strcmp(argv[2], "paired") == 0)
    {
      return kfence_perf_paired();
    }

  if (argc == 3 && strcmp(argv[1], "perf") == 0 &&
      strcmp(argv[2], "breakdown") == 0)
    {
      return kfence_perf_breakdown();
    }

  if (argc >= 2 && argc <= 4 && strcmp(argv[1], "fuzz") == 0)
    {
      return kfence_fuzz(argc, argv);
    }

  if (argc >= 2 && argc <= 4 && strcmp(argv[1], "soak") == 0 &&
      (argc < 3 || parse_number(argv[2], 1, 3600, &seconds)) &&
      (argc < 4 || parse_number(argv[3], 1, KFENCE_SOAK_MAX, &workers)))
    {
      return kfence_soak(seconds, workers);
    }

  if (argc == 2 && strcmp(argv[1], "fields") == 0)
    {
      return kfence_fields();
    }

  if (argc == 2 && strcmp(argv[1], "frag") == 0)
    {
      return kfence_frag();
    }

  if (argc == 2 && strcmp(argv[1], "allocpath") == 0)
    {
      return kfence_allocpath();
    }

  if (argc == 2 && strcmp(argv[1], "diag") == 0)
    {
      mm_kfence_stats();
      return kfence_frag();
    }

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
  if (argc == 2 && strcmp(argv[1], "leak-malign") == 0)
    {
      return kfence_leak_malign();
    }

  if (argc == 2 && strcmp(argv[1], "leak-trend") == 0)
    {
      return kfence_leak_trend();
    }

  if (argc == 2 && strcmp(argv[1], "leak-epoch") == 0)
    {
      return kfence_leak_epoch();
    }

  if (argc == 2 && strcmp(argv[1], "leak-big") == 0)
    {
      return kfence_leak_big();
    }

  if (argc == 2 && strcmp(argv[1], "leak-holdout") == 0)
    {
      return kfence_leak_holdout();
    }

  if (argc == 2 && strcmp(argv[1], "leak-scanbench") == 0)
    {
      return kfence_leak_bench(true);
    }

  if (argc == 2 && strcmp(argv[1], "leak-bench") == 0)
    {
      return kfence_leak_bench(false);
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
  if ((argc == 2 || argc == 3) && strcmp(argv[1], "leak-eval") == 0)
    {
      return kfence_leak_eval(argc, argv);
    }

  if (argc >= 2 && strcmp(argv[1], "all") == 0)
    {
      return kfence_all(argc, argv);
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

#endif

  printf("Usage: kfence help\n");
  return EXIT_FAILURE;
}
