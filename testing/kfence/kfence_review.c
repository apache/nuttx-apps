/****************************************************************************
 * apps/testing/kfence/kfence_review.c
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

#ifdef CONFIG_MM_KFENCE_LEAK
#include <errno.h>
#include <limits.h>
#include <malloc.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include <nuttx/compiler.h>
#include <nuttx/mm/kfence.h>

#include "kfence_review.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#define KFENCE_ATTR_N 40
#define KFENCE_ATTR_SIZE 96

static FAR void *g_attr_legal[KFENCE_ATTR_N];
static FAR void *g_attr_leak[KFENCE_ATTR_N];

static noinline_function FAR void *attr_alloc_legal(void)
{
  FAR unsigned char *p = malloc(KFENCE_ATTR_SIZE);

  if (p != NULL)
    {
      p[0] = 0x81;
      p[1] = 0x81;
    }

  return p;
}

static noinline_function FAR void *attr_alloc_leak(void)
{
  FAR unsigned char *p = malloc(KFENCE_ATTR_SIZE);

  if (p != NULL)
    {
      p[0] = 0x82;
      p[1] = 0x82;
      p[2] = 0x82;
    }

  return p;
}

static void attr_fill(FAR void **arr, int first, int last, int leak)
{
  int i;

  for (i = first; i < last; i++)
    {
      arr[i] = leak ? attr_alloc_leak() : attr_alloc_legal();
    }
}

static void attr_free_range(FAR void **arr, int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      free(arr[i]);
      arr[i] = NULL;
    }
}

struct attr_group_s
{
  int found;
  unsigned int count;
  unsigned long long bytes;
  int score;
  unsigned int first_over;
  FAR void *site_pc;
  FAR void *rep_mem;
  unsigned long long rep_size;
  int warned;
  int pending;
};

/* Find the group whose representative object is arr[0]
 * (oldest object of that call site).  Returns how many
 * groups match the (count, bytes) signature, so the caller
 * can show signature lookup alone would be ambiguous.
 */

static int attr_find(FAR void **arr, unsigned int sig_count,
                     unsigned long long sig_bytes,
                     FAR struct attr_group_s *out)
{
  struct mm_kfence_leak_observation_s obs;
  int sig_matches = 0;
  int idx;

  memset(out, 0, sizeof(*out));
  for (idx = 0; mm_kfence_leak_observe_group(idx, &obs) > 0; idx++)
    {
      if (obs.count == sig_count && obs.bytes == sig_bytes)
        {
          sig_matches++;
        }

      if (obs.rep_mem == arr[0] && arr[0] != NULL)
        {
          out->found = 1;
          out->count = obs.count;
          out->bytes = obs.bytes;
          out->score = obs.retained_score;
          out->first_over = obs.first_over_seq;
          out->site_pc = obs.site_pc;
          out->rep_mem = obs.rep_mem;
          out->rep_size = obs.rep_size;
          out->warned = obs.warned;
          out->pending = obs.pending;
        }
    }

  return sig_matches;
}

static int kfence_leak_attr(void)
{
  struct attr_group_s legal;
  struct attr_group_s leak;
  int warn[4];
  int shown_new[4];
  int suppressed[4];
  int sig_matches;
  unsigned int leak_first_over = 0;
  int ok = 1;
  int scan;

  attr_free_range(g_attr_legal, 0, KFENCE_ATTR_N);
  attr_free_range(g_attr_leak, 0, KFENCE_ATTR_N);

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  attr_fill(g_attr_legal, 0, 10, 0);
  attr_fill(g_attr_leak, 0, 10, 1);

  for (scan = 0; scan < 4; scan++)
    {
      int sp;
      int sn;
      int def;
      int mw;

      if (scan == 1)
        {
          usleep(2200000); /* age feature T */
          attr_fill(g_attr_legal, 10, 20, 0);
          attr_fill(g_attr_leak, 10, 20, 1);
        }
      else if (scan == 2)
        {
          attr_free_range(g_attr_legal, 10, 20); /* falls */
          attr_fill(g_attr_leak, 20, 30, 1);     /* grows */
        }
      else if (scan == 3)
        {
          attr_fill(g_attr_leak, 30, 40, 1);
        }

      warn[scan] = mm_kfence_leak_scan();
      mm_kfence_leak_scan_stats(&sp, &sn, &def, &mw);
      shown_new[scan] = sn;
      suppressed[scan] = mm_kfence_leak_last_suppressed();
      sig_matches = attr_find(g_attr_leak, 20,
                              20 * KFENCE_ATTR_SIZE, &leak);
      attr_find(g_attr_legal, 20, 20 * KFENCE_ATTR_SIZE,
                &legal);
      printf("KFENCE LEAK ATTR scan%d warnings=%d "
             "shown_new=%d suppressed=%d "
             "legal=%u/%llu score=%d leak=%u/%llu score=%d "
             "sig20_matches=%d\n",
             scan + 1, warn[scan], shown_new[scan],
             suppressed[scan],
             legal.count, legal.bytes, legal.score,
             leak.count, leak.bytes, leak.score,
             sig_matches);

      if (scan == 0)
        {
          ok = ok && warn[0] == 0 && legal.found && leak.found &&
               legal.count == 10 && leak.count == 10 &&
               legal.score == 0 && leak.score == 0 &&
               legal.site_pc != leak.site_pc &&
               legal.rep_mem == g_attr_legal[0] &&
               leak.rep_mem == g_attr_leak[0];
        }
      else if (scan == 1)
        {
          /* Identical count/bytes/score: signature lookup
           * matches 2 groups, attribution by rep is exact.
           */

          ok = ok && warn[1] == 0 && sig_matches == 2 &&
               legal.count == 20 && leak.count == 20 &&
               legal.bytes == leak.bytes &&
               legal.score == 50 && leak.score == 50 &&
               legal.first_over == 0 && leak.first_over == 0;
        }
      else if (scan == 2)
        {
          leak_first_over = leak.first_over;
          ok = ok && warn[2] == 1 && shown_new[2] == 1 &&
               suppressed[2] == 0 &&
               legal.count == 10 && legal.score == 20 &&
               legal.warned == 0 && legal.first_over == 0 &&
               leak.count == 30 && leak.score == 70 &&
               leak.warned == 1 && leak.pending == 0 &&
               leak.rep_mem == g_attr_leak[0] &&
               leak.rep_size == KFENCE_ATTR_SIZE &&
               leak_first_over != 0;
        }
      else
        {
          ok = ok && warn[3] == 1 && shown_new[3] == 0 &&
               suppressed[3] == 1 &&
               legal.count == 10 && legal.score == 20 &&
               leak.count == 40 && leak.score == 70 &&
               leak.warned == 1 &&
               leak.first_over == leak_first_over;
        }
    }

  mm_kfence_leak_stop();
  attr_free_range(g_attr_legal, 0, KFENCE_ATTR_N);
  attr_free_range(g_attr_leak, 0, KFENCE_ATTR_N);

  printf("KFENCE LEAK ATTR DONE isolation=rep_addr "
         "warn_shown_scan=3 first_over_scan_rel=3 "
         "suppressed_scan=4 verdict=%s\n",
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

static void blind_ratio(FAR char *buf, size_t len,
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

#define KFENCE_BLIND_GROUPS 11
#define KFENCE_BLIND_SCANS 4
#define KFENCE_BLIND_MAXN 24

#define KFENCE_BLIND_ALLOC(name, size, marker)                            \
  static noinline_function FAR void *name(void)                           \
  {                                                                       \
    FAR unsigned char *p = malloc(size);                                  \
    if (p != NULL)                                                        \
      {                                                                   \
        p[0] = marker;                                                    \
        p[1] = marker;                                                    \
      }                                                                   \
    return p;                                                             \
  }

KFENCE_BLIND_ALLOC(blind_alloc_cache, 64, 0x91)
KFENCE_BLIND_ALLOC(blind_alloc_pool, 80, 0x92)
KFENCE_BLIND_ALLOC(blind_alloc_burst, 112, 0x93)
KFENCE_BLIND_ALLOC(blind_alloc_stage, 144, 0x94)
KFENCE_BLIND_ALLOC(blind_alloc_twostep, 208, 0x95)
KFENCE_BLIND_ALLOC(blind_alloc_fixed, 96, 0x96)
KFENCE_BLIND_ALLOC(blind_alloc_slow, 128, 0x97)
KFENCE_BLIND_ALLOC(blind_alloc_exit, 192, 0x98)
KFENCE_BLIND_ALLOC(blind_alloc_single, 176, 0x99)
KFENCE_BLIND_ALLOC(blind_alloc_multi, 240, 0x9a)

static noinline_function FAR void *blind_alloc_varsize(size_t s)
{
  FAR unsigned char *p = malloc(s);

  if (p != NULL)
    {
      p[0] = 0x9b;
      p[1] = 0x9b;
      p[2] = 0x9b;
    }

  return p;
}

typedef FAR void *(*blind_alloc_fn)(void);

static const blind_alloc_fn g_blind_alloc[KFENCE_BLIND_GROUPS] =
{
  blind_alloc_cache, blind_alloc_pool, blind_alloc_burst,
  blind_alloc_stage, blind_alloc_twostep, blind_alloc_fixed,
  NULL /* varsize */, blind_alloc_slow, blind_alloc_exit,
  blind_alloc_single, blind_alloc_multi
};

static FAR const char *const g_blind_name[KFENCE_BLIND_GROUPS] =
{
  "cache-cap", "pool-cycle", "burst-release", "stage-init",
  "cache-two-step", "fixed-backlog", "varlen-backlog",
  "slow-leak", "exit-leftover", "single-static",
  "multi-backlog"
};

/* Pre-registered labels: 1 = leak (should warn), 0 = legal. */

static const int g_blind_label[KFENCE_BLIND_GROUPS] =
{
  0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1
};

#define KFENCE_ROW(...) {__VA_ARGS__}

static const unsigned int
  g_blind_target[KFENCE_BLIND_GROUPS][KFENCE_BLIND_SCANS] =
{
  KFENCE_ROW(8, 16, 16, 16),    /* cache-cap */
  KFENCE_ROW(12, 12, 6, 12),    /* pool-cycle */
  KFENCE_ROW(20, 20, 4, 4),     /* burst-release */
  KFENCE_ROW(4, 12, 12, 12),    /* stage-init */
  KFENCE_ROW(8, 16, 24, 24),    /* cache-two-step: hard legal */
  KFENCE_ROW(6, 12, 18, 24),    /* fixed-backlog */
  KFENCE_ROW(6, 12, 18, 24),    /* varlen-backlog */
  KFENCE_ROW(10, 11, 12, 13),   /* slow-leak */
  KFENCE_ROW(6, 12, 12, 12),    /* exit-leftover (child) */
  KFENCE_ROW(1, 1, 1, 1),       /* single-static: hard leak */
  KFENCE_ROW(5, 10, 15, 20)     /* multi-backlog */
};

static FAR void *g_blind_ptr[KFENCE_BLIND_GROUPS][KFENCE_BLIND_MAXN];
static unsigned int g_blind_count[KFENCE_BLIND_GROUPS];
static volatile int g_blind_phase;

static int blind_fill(int group, unsigned int first,
                      unsigned int last)
{
  unsigned int i;
  int ok = 1;

  for (i = first; i < last; i++)
    {
      if (group == 6)
        {
          /* varlen: mean size rises every interval */

          size_t s = 160 + 32 * (i / 6);

          g_blind_ptr[group][i] = blind_alloc_varsize(s);
        }
      else
        {
          g_blind_ptr[group][i] = g_blind_alloc[group]();
        }

      ok = ok && g_blind_ptr[group][i] != NULL;
    }

  return ok;
}

static int blind_adjust(int group, unsigned int target)
{
  unsigned int i;
  int ok = 1;

  if (g_blind_count[group] < target)
    {
      ok = blind_fill(group, g_blind_count[group], target);
    }
  else
    {
      for (i = target; i < g_blind_count[group]; i++)
        {
          free(g_blind_ptr[group][i]);
          g_blind_ptr[group][i] = NULL;
        }
    }

  g_blind_count[group] = target;
  return ok;
}

static void blind_free_all(void)
{
  int group;
  unsigned int i;

  for (group = 0; group < KFENCE_BLIND_GROUPS; group++)
    {
      for (i = 0; i < KFENCE_BLIND_MAXN; i++)
        {
          free(g_blind_ptr[group][i]);
          g_blind_ptr[group][i] = NULL;
        }

      g_blind_count[group] = 0;
    }
}

static int blind_exit_child(int argc, FAR char *argv[])
{
  while (g_blind_phase < 1)
    {
      usleep(10000);
    }

  blind_fill(8, 0, 6);
  g_blind_count[8] = 6;
  g_blind_phase = 2;
  while (g_blind_phase < 3)
    {
      usleep(10000);
    }

  blind_fill(8, 6, 12);
  g_blind_count[8] = 12;
  g_blind_phase = 4;
  return 0; /* exits holding the blocks: label = leak */
}

static int blind_wait(int target)
{
  int waited_ms = 0;

  while (g_blind_phase < target && waited_ms < 5000)
    {
      usleep(10000);
      waited_ms += 10;
    }

  return g_blind_phase >= target;
}

static int kfence_leak_blind(void)
{
  static const int defaults[5] =
  {
    20, 30, 20, 30, 20
  };

  int w[5] =
  {
    0
  };

  int first_warn[KFENCE_BLIND_GROUPS];
  int last_score[KFENCE_BLIND_GROUPS];
  int tp = 0;
  int fp = 0;
  int fn = 0;
  int tn = 0;
  int delay_sum = 0;
  int ok = 1;
  int pid;
  int scan;
  int group;
  int i;
  char prec[16];
  char rec[16];
  char f1[16];
  char delay[16];

  for (group = 0; group < KFENCE_BLIND_GROUPS; group++)
    {
      first_warn[group] = 0;
      last_score[group] = -1;
    }

  ok = mm_kfence_leak_get_weights(w) == 1 && ok;
  for (i = 0; i < 5; i++)
    {
      ok = ok && w[i] == defaults[i];
    }

  printf("KFENCE LEAK BLIND labels=built-in "
         "weights_frozen=%d/%d/%d/%d/%d threshold=60 "
         "groups=%d accounting_only=1\n",
         w[0], w[1], w[2], w[3], w[4], KFENCE_BLIND_GROUPS);

  blind_free_all();
  g_blind_phase = 0;
  pid = task_create("kfence-blind", 100, 4096,
                    blind_exit_child, NULL);
  if (pid < 0)
    {
      printf("KFENCE LEAK BLIND task_create failed pid=%d\n",
             pid);
      return 1;
    }

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      task_delete(pid);
      return EXIT_FAILURE;
    }

  for (group = 0; group < KFENCE_BLIND_GROUPS; group++)
    {
      if (group == 8)
        {
          continue; /* child fills after epoch opens */
        }

      ok = blind_adjust(group, g_blind_target[group][0]) && ok;
    }

  g_blind_phase = 1;
  if (!blind_wait(2))
    {
      task_delete(pid);
      mm_kfence_leak_stop();
      blind_free_all();
      return EXIT_FAILURE;
    }

  for (scan = 0; scan < KFENCE_BLIND_SCANS; scan++)
    {
      int warnings;

      if (scan == 1)
        {
          usleep(2200000);
          g_blind_phase = 3;
          if (!blind_wait(4))
            {
              task_delete(pid);
              mm_kfence_leak_stop();
              blind_free_all();
              return EXIT_FAILURE;
            }

          usleep(300000); /* child TCB disappears */
        }

      if (scan > 0)
        {
          for (group = 0; group < KFENCE_BLIND_GROUPS; group++)
            {
              if (group == 8)
                {
                  continue;
                }

              ok = blind_adjust(group,
                                g_blind_target[group][scan]) &&
                   ok;
            }
        }

      warnings = mm_kfence_leak_scan();
      for (group = 0; group < KFENCE_BLIND_GROUPS; group++)
        {
          struct attr_group_s g;

          attr_find(g_blind_ptr[group], 0, 0, &g);
          if (!g.found || g.count != g_blind_target[group][scan])
            {
              ok = 0;
              printf("KFENCE LEAK BLIND scan%d group=%s "
                     "found=%d count=%u target=%u\n",
                     scan + 1, g_blind_name[group], g.found,
                     g.count, g_blind_target[group][scan]);
              continue;
            }

          last_score[group] = g.score;
          if (first_warn[group] == 0 && g.warned)
            {
              first_warn[group] = scan + 1;
            }
        }

      printf("KFENCE LEAK BLIND scan%d warnings=%d\n",
             scan + 1, warnings);
    }

  mm_kfence_leak_stop();
  blind_free_all();

  for (group = 0; group < KFENCE_BLIND_GROUPS; group++)
    {
      int warned = first_warn[group] != 0;
      FAR const char *outcome;

      if (g_blind_label[group] && warned)
        {
          tp++;
          delay_sum += first_warn[group];
          outcome = "TP";
        }
      else if (g_blind_label[group])
        {
          fn++;
          outcome = "FN";
        }
      else if (warned)
        {
          fp++;
          outcome = "FP";
        }
      else
        {
          tn++;
          outcome = "TN";
        }

      printf("KFENCE LEAK BLIND group=%s label=%s "
             "first_warn_scan=%d last_score=%d outcome=%s\n",
             g_blind_name[group],
             g_blind_label[group] ? "leak" : "legal",
             first_warn[group], last_score[group], outcome);
    }

  blind_ratio(prec, sizeof(prec), tp, tp + fp);
  blind_ratio(rec, sizeof(rec), tp, tp + fn);
  blind_ratio(f1, sizeof(f1), 2 * tp, 2 * tp + fp + fn);
  if (tp > 0)
    {
      int v = (delay_sum * 100 + tp / 2) / tp;

      snprintf(delay, sizeof(delay), "%d.%02d", v / 100, v % 100);
    }
  else
    {
      snprintf(delay, sizeof(delay), "na");
    }

  ok = ok && tp + fp + fn + tn == KFENCE_BLIND_GROUPS;
  ok = mm_kfence_leak_get_weights(w) == 1 && ok;
  for (i = 0; i < 5; i++)
    {
      ok = ok && w[i] == defaults[i];
    }

  printf("KFENCE LEAK BLIND DONE TP=%d FP=%d FN=%d TN=%d "
         "precision=%s recall=%s f1=%s "
         "mean_first_warn_scan=%s weights_frozen=1 "
         "verdict=%s\n",
         tp, fp, fn, tn, prec, rec, f1, delay,
         ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#define KFENCE_SCOPE_MAX 320

#define SCOPE_ST_EMPTY   0
#define SCOPE_ST_OUT     1
#define SCOPE_ST_FREED   2
#define SCOPE_ST_HANDED  3
#define SCOPE_ST_CACHE   4

#define SCOPE_V_CLEAN        0
#define SCOPE_V_LEFTOVER     1
#define SCOPE_V_INCONCLUSIVE 2

struct scope_entry_s
{
  FAR void *mem;
  size_t size;
  int state;
  unsigned int seq;
};

struct scope_ctx_s
{
  int active;
  int allocs;
  int frees;
  int handoffs;
  int cache_keeps;
  int reallocs;
  int realloc_moves;
  int realloc_fails;
  int untracked;
  int bypass_declared;
  int errors;
  unsigned int dropped0;
  unsigned int sampled0;
};

struct scope_result_s
{
  int verdict;
  int leftover;
  unsigned long long leftover_bytes;
  FAR void *first_mem;
  size_t first_size;
  int coverage_complete;
  unsigned int dropped_delta;
  unsigned int sampled_delta;
};

static struct scope_entry_s g_scope_entries[KFENCE_SCOPE_MAX];
static struct scope_ctx_s g_scope;
static unsigned int g_scope_seq;

static int scope_begin(void)
{
  if (g_scope.active)
    {
      return -1;
    }

  memset(g_scope_entries, 0, sizeof(g_scope_entries));
  memset(&g_scope, 0, sizeof(g_scope));
  mm_kfence_perf_stats(NULL, &g_scope.dropped0,
                       &g_scope.sampled0, NULL, NULL);
  g_scope.active = 1;
  return 0;
}

static FAR struct scope_entry_s *scope_find_out(FAR void *mem)
{
  int i;

  for (i = 0; i < KFENCE_SCOPE_MAX; i++)
    {
      if (g_scope_entries[i].state == SCOPE_ST_OUT &&
          g_scope_entries[i].mem == mem)
        {
          return &g_scope_entries[i];
        }
    }

  return NULL;
}

static FAR void *scope_alloc(size_t size)
{
  FAR void *p;
  int i;

  if (!g_scope.active)
    {
      return NULL;
    }

  p = malloc(size);
  if (p == NULL)
    {
      g_scope.errors++;
      return NULL;
    }

  for (i = 0; i < KFENCE_SCOPE_MAX; i++)
    {
      if (g_scope_entries[i].state == SCOPE_ST_EMPTY)
        {
          g_scope_entries[i].mem = p;
          g_scope_entries[i].size = size;
          g_scope_entries[i].state = SCOPE_ST_OUT;
          g_scope_entries[i].seq = ++g_scope_seq;
          g_scope.allocs++;
          if (!mm_kfence_is_tracked(p))
            {
              g_scope.untracked++;
            }

          return p;
        }
    }

  /* Registry full: coverage can no longer be complete. */

  g_scope.errors++;
  free(p);
  return NULL;
}

static int scope_account(FAR void *mem, int state)
{
  FAR struct scope_entry_s *e;

  if (!g_scope.active)
    {
      return -1;
    }

  e = scope_find_out(mem);
  if (e == NULL)
    {
      /* Unknown or already-accounted block: reject, and do
       * not free it here -- ownership is unclear.
       */

      g_scope.errors++;
      return -1;
    }

  e->state = state;
  return 0;
}

static int scope_free(FAR void *mem)
{
  if (scope_account(mem, SCOPE_ST_FREED) < 0)
    {
      return -1;
    }

  g_scope.frees++;
  free(mem);
  return 0;
}

static int scope_handoff(FAR void *mem)
{
  if (scope_account(mem, SCOPE_ST_HANDED) < 0)
    {
      return -1;
    }

  g_scope.handoffs++;
  return 0;
}

static int scope_keep_cache(FAR void *mem)
{
  if (scope_account(mem, SCOPE_ST_CACHE) < 0)
    {
      return -1;
    }

  g_scope.cache_keeps++;
  return 0;
}

static void scope_note_bypass(int n)
{
  if (g_scope.active && n > 0)
    {
      g_scope.bypass_declared += n;
    }
}

static FAR void *scope_realloc(FAR void *mem, size_t size)
{
  FAR struct scope_entry_s *e;
  FAR void *q;

  if (!g_scope.active)
    {
      return NULL;
    }

  e = scope_find_out(mem);
  if (e == NULL)
    {
      g_scope.errors++;
      return NULL;
    }

  q = realloc(mem, size);
  if (q == NULL)
    {
      /* Failure: old block and its entry survive unchanged. */

      g_scope.realloc_fails++;
      return NULL;
    }

  g_scope.reallocs++;
  if (q != mem)
    {
      g_scope.realloc_moves++;
    }

  e->mem = q;
  e->size = size;
  return q;
}

static int scope_entries_at(FAR void *mem)
{
  int i;
  int n = 0;

  for (i = 0; i < KFENCE_SCOPE_MAX; i++)
    {
      if (g_scope_entries[i].state != SCOPE_ST_EMPTY &&
          g_scope_entries[i].mem == mem)
        {
          n++;
        }
    }

  return n;
}

static int scope_end(FAR struct scope_result_s *r)
{
  unsigned int dropped1;
  unsigned int sampled1;
  int i;

  if (!g_scope.active)
    {
      return -1;
    }

  memset(r, 0, sizeof(*r));
  for (i = 0; i < KFENCE_SCOPE_MAX; i++)
    {
      if (g_scope_entries[i].state == SCOPE_ST_OUT)
        {
          if (r->leftover == 0)
            {
              r->first_mem = g_scope_entries[i].mem;
              r->first_size = g_scope_entries[i].size;
            }

          r->leftover++;
          r->leftover_bytes += g_scope_entries[i].size;
          printf("KFENCE SCOPE leftover addr=%p size=%lu "
                 "seq=%u\n",
                 g_scope_entries[i].mem,
                 (unsigned long)g_scope_entries[i].size,
                 g_scope_entries[i].seq);
        }
    }

  mm_kfence_perf_stats(NULL, &dropped1, &sampled1, NULL, NULL);
  r->dropped_delta = dropped1 - g_scope.dropped0;
  r->sampled_delta = sampled1 - g_scope.sampled0;
  r->coverage_complete = r->dropped_delta == 0 &&
                         r->sampled_delta == 0 &&
                         g_scope.untracked == 0 &&
                         g_scope.bypass_declared == 0 &&
                         g_scope.errors == 0;
  r->verdict = r->leftover > 0 ? SCOPE_V_LEFTOVER :
               r->coverage_complete ? SCOPE_V_CLEAN :
                                      SCOPE_V_INCONCLUSIVE;
  g_scope.active = 0;
  return 0;
}

static FAR const char *scope_verdict_name(int verdict)
{
  return verdict == SCOPE_V_CLEAN ? "CLEAN" :
         verdict == SCOPE_V_LEFTOVER ? "LEFTOVER" :
                                       "INCONCLUSIVE";
}

/* Scenario 1: a single unreturned object is caught. */

static int scope_case_single(void)
{
  struct scope_result_s r;
  FAR unsigned char *keep;
  FAR unsigned char *temp;
  int ok;

  scope_begin();
  keep = scope_alloc(128);
  temp = scope_alloc(64);
  if (keep != NULL)
    {
      memset(keep, 0x61, 128);
    }

  scope_free(temp);
  scope_end(&r);
  ok = keep != NULL && r.verdict == SCOPE_V_LEFTOVER &&
       r.leftover == 1 && r.leftover_bytes == 128 &&
       r.first_mem == (FAR void *)keep && r.first_size == 128 &&
       r.coverage_complete;
  printf("KFENCE SCOPE case=single-leftover verdict=%s "
         "leftover=%d bytes=%llu addr=%p size=%lu "
         "coverage=%s result=%s\n",
         scope_verdict_name(r.verdict), r.leftover,
         r.leftover_bytes, r.first_mem,
         (unsigned long)r.first_size,
         r.coverage_complete ? "complete" : "incomplete",
         ok ? "PASS" : "FAIL");
  free(keep); /* business cleanup after the report */
  return ok;
}

/* Scenario 2: declared retained cache is not a false alarm;
 * cache allocated before the scope is not counted either.
 */

static int scope_case_cache(void)
{
  struct scope_result_s r;
  FAR void *pre[2];
  FAR void *cache[2];
  FAR void *temp;
  int ok;
  int i;

  for (i = 0; i < 2; i++)
    {
      pre[i] = malloc(64);
    }

  scope_begin();
  for (i = 0; i < 2; i++)
    {
      cache[i] = scope_alloc(96);
      scope_keep_cache(cache[i]);
    }

  temp = scope_alloc(64);
  scope_free(temp);
  scope_end(&r);
  ok = r.verdict == SCOPE_V_CLEAN && r.leftover == 0 &&
       g_scope.cache_keeps == 2 && r.coverage_complete;
  printf("KFENCE SCOPE case=legal-cache verdict=%s "
         "leftover=%d cache_keeps=%d pre_existing=2 "
         "coverage=%s result=%s\n",
         scope_verdict_name(r.verdict), r.leftover,
         g_scope.cache_keeps,
         r.coverage_complete ? "complete" : "incomplete",
         ok ? "PASS" : "FAIL");
  for (i = 0; i < 2; i++)
    {
      free(cache[i]);
      free(pre[i]);
    }

  return ok;
}

/* Scenario 3: explicit handoff transfers ownership; the
 * consumer frees after scope end.  Handoff outside an
 * active scope is rejected.
 */

static int scope_case_handoff(void)
{
  struct scope_result_s r;
  FAR void *a;
  FAR void *b;
  int rejected;
  int ok;

  rejected = scope_handoff(NULL) < 0;
  scope_begin();
  a = scope_alloc(80);
  b = scope_alloc(80);
  scope_handoff(a);
  scope_handoff(b);
  scope_end(&r);
  ok = rejected && r.verdict == SCOPE_V_CLEAN &&
       r.leftover == 0 && g_scope.handoffs == 2 &&
       r.coverage_complete;
  printf("KFENCE SCOPE case=handoff verdict=%s leftover=%d "
         "handoffs=%d outside_scope_rejected=%d coverage=%s "
         "result=%s\n",
         scope_verdict_name(r.verdict), r.leftover,
         g_scope.handoffs, rejected,
         r.coverage_complete ? "complete" : "incomplete",
         ok ? "PASS" : "FAIL");
  free(a); /* consumer side */
  free(b);
  return ok;
}

/* Scenario 4: same-address reuse.  Tracked reuse is
 * deliberately delayed by quarantine and heap chunk
 * coalescing makes the exact return address
 * nondeterministic, so A is allocated under the runtime
 * bypass (untracked, freed straight back to the heap,
 * flanked by held guards so its chunk cannot coalesce)
 * and same-size blocks are then held until the heap hands
 * A's exact address back as B.  Sequence tagging must
 * report exactly one leftover (B), never the retired A
 * plus B.  Coverage is honestly incomplete here (A was
 * untracked, guards are declared bypass); the LEFTOVER
 * verdict does not depend on it.
 */

#define KFENCE_SCOPE_REUSE_HOLD 64

static FAR void *g_scope_reuse_held[KFENCE_SCOPE_REUSE_HOLD];

static int scope_case_reuse(void)
{
  struct scope_result_s r;
  FAR void *guard1;
  FAR void *guard2;
  FAR void *addr_a;
  FAR void *found = NULL;
  int held = 0;
  int prev;
  int entries_at;
  int outstanding_at;
  int ok;
  int i;

  scope_begin();
  prev = mm_kfence_perf_set_sample_override(-1);
  guard1 = malloc(64);
  /* Untracked A requests the tracked effective size, so
   * its chunk is exactly the size a tracked 96 B block
   * needs and can be handed back whole.
   */

  addr_a = scope_alloc(96 + mm_kfence_tracked_extra());
  guard2 = malloc(64);
  scope_note_bypass(2);
  scope_free(addr_a);
  mm_kfence_perf_set_sample_override(prev);
  for (i = 0; i < KFENCE_SCOPE_REUSE_HOLD; i++)
    {
      FAR void *p = scope_alloc(96);

      if (p == NULL)
        {
          break;
        }

      if (p == addr_a)
        {
          found = p;
          break;
        }

      g_scope_reuse_held[held++] = p;
    }

  for (i = 0; i < held; i++)
    {
      scope_free(g_scope_reuse_held[i]);
      g_scope_reuse_held[i] = NULL;
    }

  entries_at = scope_entries_at(addr_a);
  outstanding_at = 0;
  for (i = 0; i < KFENCE_SCOPE_MAX; i++)
    {
      if (g_scope_entries[i].state == SCOPE_ST_OUT &&
          g_scope_entries[i].mem == addr_a)
        {
          outstanding_at++;
        }
    }

  scope_end(&r);
  ok = found != NULL && entries_at == 2 &&
       outstanding_at == 1 &&
       r.verdict == SCOPE_V_LEFTOVER && r.leftover == 1 &&
       r.first_mem == addr_a && r.first_size == 96 &&
       g_scope.untracked == 1 &&
       g_scope.bypass_declared == 2 && !r.coverage_complete;
  printf("KFENCE SCOPE case=same-address-reuse verdict=%s "
         "addr=%p reuse_obtained=%d held_search=%d "
         "entries_at_addr=%d outstanding_at_addr=%d "
         "leftover=%d a_untracked_bypass=1 coverage=%s "
         "result=%s\n",
         scope_verdict_name(r.verdict), addr_a,
         found != NULL, held, entries_at, outstanding_at,
         r.leftover,
         r.coverage_complete ? "complete" : "incomplete",
         ok ? "PASS" : "FAIL");
  free(found);
  free(guard1);
  free(guard2);
  return ok;
}

/* Scenario 5: realloc move retires the old address and the
 * entry follows the block; realloc failure leaves the old
 * entry outstanding and unchanged.
 */

static int scope_case_realloc(void)
{
  struct scope_result_s r;
  FAR unsigned char *p;
  FAR unsigned char *q;
  FAR void *guard;
  FAR void *old_addr;
  int moved;
  int content_ok;
  int ok_move;
  int ok_fail;
  int i;

  scope_begin();
  p = scope_alloc(64);
  guard = scope_alloc(64); /* next chunk: blocks in-place */
  if (p == NULL || guard == NULL)
    {
      scope_end(&r);
      free(p);
      free(guard);
      return 0;
    }

  scope_keep_cache(guard);
  for (i = 0; i < 64; i++)
    {
      p[i] = (unsigned char)(0x40 + i);
    }

  old_addr = p;
  q = scope_realloc(p, 8192);
  moved = q != NULL && (FAR void *)q != old_addr;
  content_ok = q != NULL;
  if (content_ok)
    {
      for (i = 0; i < 64; i++)
        {
          if (q[i] != (unsigned char)(0x40 + i))
            {
              content_ok = 0;
              break;
            }
        }
    }

  scope_end(&r);
  ok_move = q != NULL && moved && content_ok &&
            r.verdict == SCOPE_V_LEFTOVER &&
            r.leftover == 1 && r.first_mem == (FAR void *)q &&
            r.first_size == 8192 &&
            g_scope.realloc_moves == 1;
  printf("KFENCE SCOPE case=realloc-move verdict=%s "
         "old=%p new=%p moved=%d size=%lu content_ok=%d "
         "leftover=%d result=%s\n",
         scope_verdict_name(r.verdict), old_addr, (FAR void *)q,
         moved, (unsigned long)r.first_size, content_ok,
         r.leftover, ok_move ? "PASS" : "FAIL");
  free(q == NULL ? p : q);
  free(guard);

  scope_begin();
  p = scope_alloc(64);
  if (p == NULL)
    {
      scope_end(&r);
      return 0;
    }

  q = scope_realloc(p, 256 * 1024 * 1024);
  ok_fail = scope_free(q == NULL ? p : q) == 0 &&
            g_scope.realloc_fails == 1;
  scope_end(&r);
  ok_fail = ok_fail && r.verdict == SCOPE_V_CLEAN &&
            r.leftover == 0;
  printf("KFENCE SCOPE case=realloc-fail verdict=%s "
         "leftover=%d realloc_fails=%d result=%s\n",
         scope_verdict_name(r.verdict), r.leftover,
         g_scope.realloc_fails, ok_fail ? "PASS" : "FAIL");
  return ok_move && ok_fail;
}

/* Scenario 6: incomplete coverage must not read as clean.
 * Sampling is forced to 1/1000 and one bypass allocation is
 * declared; everything registered is freed, yet the verdict
 * must be INCONCLUSIVE with clean=0, never CLEAN.
 */

static int scope_case_coverage(void)
{
  struct scope_result_s r;
  FAR void *blocks[8];
  FAR void *bypass;
  int prev;
  int ok;
  int i;

  prev = mm_kfence_perf_set_sample_override(1000);
  scope_begin();
  for (i = 0; i < 8; i++)
    {
      blocks[i] = scope_alloc(64);
    }

  bypass = malloc(64); /* unregistered, declared below */
  scope_note_bypass(1);
  free(bypass);
  for (i = 0; i < 8; i++)
    {
      scope_free(blocks[i]);
    }

  scope_end(&r);
  mm_kfence_perf_set_sample_override(prev);
  ok = r.leftover == 0 &&
       r.verdict == SCOPE_V_INCONCLUSIVE &&
       !r.coverage_complete &&
       (r.sampled_delta > 0 || g_scope.untracked > 0) &&
       g_scope.bypass_declared == 1;
  printf("KFENCE SCOPE case=incomplete-coverage verdict=%s "
         "leftover=%d clean=0 coverage=incomplete "
         "sampled_out_delta=%u dropped_delta=%u "
         "untracked=%d bypass_declared=%d result=%s\n",
         scope_verdict_name(r.verdict), r.leftover,
         r.sampled_delta, r.dropped_delta, g_scope.untracked,
         g_scope.bypass_declared, ok ? "PASS" : "FAIL");
  return ok;
}

static int kfence_scope(void)
{
  unsigned int ov0;
  unsigned int uaf0;
  unsigned int df0;
  unsigned int ov1;
  unsigned int uaf1;
  unsigned int df1;
  int w0[5];
  int w1[5];
  int pass = 0;
  int weights_unchanged;
  int reports_zero;
  int ok;

  if (!mm_kfence_counters(NULL, &ov0, &uaf0, &df0))
    {
      printf("KFENCE SCOPE SUMMARY verdict=SKIP "
             "(detector disabled)\n");
      return 1;
    }

  mm_kfence_leak_get_weights(w0);
  pass += scope_case_single();
  pass += scope_case_cache();
  pass += scope_case_handoff();
  pass += scope_case_reuse();
  pass += scope_case_realloc();
  pass += scope_case_coverage();
  mm_kfence_leak_get_weights(w1);
  mm_kfence_counters(NULL, &ov1, &uaf1, &df1);
  weights_unchanged = memcmp(w0, w1, sizeof(w0)) == 0;
  reports_zero = ov1 == ov0 && uaf1 == uaf0 && df1 == df0;
  ok = pass == 6 && weights_unchanged && reports_zero;
  printf("KFENCE SCOPE DONE scenarios=6 pass=%d "
         "legs=7 leftover_legs=3 clean_legs=3 "
         "inconclusive_legs=1 weights_unchanged=%d "
         "report_delta=%u/%u/%u verdict=%s\n",
         pass, weights_unchanged, ov1 - ov0, uaf1 - uaf0,
         df1 - df0, ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#define KFENCE_FOLLOW_N 50

static FAR void *g_follow_grow[KFENCE_FOLLOW_N];
static FAR void *g_follow_flat[KFENCE_FOLLOW_N];
static FAR void *g_follow_recede[KFENCE_FOLLOW_N];
static FAR void *g_follow_vanish[KFENCE_FOLLOW_N];

static noinline_function FAR void *follow_alloc_grow(void)
{
  FAR unsigned char *p = malloc(64);

  if (p != NULL)
    {
      p[0] = 0x91;
    }

  return p;
}

static noinline_function FAR void *follow_alloc_flat(void)
{
  FAR unsigned char *p = malloc(96);

  if (p != NULL)
    {
      p[0] = 0x92;
      p[1] = 0x92;
    }

  return p;
}

static noinline_function FAR void *follow_alloc_recede(void)
{
  FAR unsigned char *p = malloc(128);

  if (p != NULL)
    {
      p[0] = 0x93;
      p[1] = 0x93;
      p[2] = 0x93;
    }

  return p;
}

static noinline_function FAR void *follow_alloc_vanish(void)
{
  FAR unsigned char *p = malloc(160);

  if (p != NULL)
    {
      p[0] = 0x94;
      p[1] = 0x94;
      p[2] = 0x94;
      p[3] = 0x94;
    }

  return p;
}

typedef FAR void *(*follow_alloc_fn)(void);

static void follow_fill(FAR void **arr, int first, int last,
                        follow_alloc_fn fn)
{
  int i;

  for (i = first; i < last; i++)
    {
      arr[i] = fn();
    }
}

static void follow_free_range(FAR void **arr, int first, int last)
{
  int i;

  for (i = first; i < last; i++)
    {
      free(arr[i]);
      arr[i] = NULL;
    }
}

static int kfence_leak_follow(void)
{
  static const int expect_warn[5] =
  {
    0, 0, 4, 1, 1
  };

  static const int expect_shown[5] =
  {
    0, 0, 4, 0, 0
  };

  static const unsigned int expect_grow[5] =
  {
    10, 20, 30, 40, 50
  };

  static const unsigned int expect_flat[5] =
  {
    10, 20, 30, 30, 30
  };

  static const unsigned int expect_recede[5] =
  {
    10, 20, 30, 20, 10
  };

  struct attr_group_s grow;
  struct attr_group_s flat;
  struct attr_group_s recede;
  struct attr_group_s vanish;
  int verbose;
  int ok = 1;
  int scan;

  follow_free_range(g_follow_grow, 0, KFENCE_FOLLOW_N);
  follow_free_range(g_follow_flat, 0, KFENCE_FOLLOW_N);
  follow_free_range(g_follow_recede, 0, KFENCE_FOLLOW_N);
  follow_free_range(g_follow_vanish, 0, KFENCE_FOLLOW_N);

  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  verbose = mm_kfence_leak_set_verbose(1);
  if (verbose < 0)
    {
      mm_kfence_leak_stop();
      return EXIT_FAILURE;
    }

  follow_fill(g_follow_grow, 0, 10, follow_alloc_grow);
  follow_fill(g_follow_flat, 0, 10, follow_alloc_flat);
  follow_fill(g_follow_recede, 0, 10, follow_alloc_recede);
  follow_fill(g_follow_vanish, 0, 10, follow_alloc_vanish);

  for (scan = 0; scan < 5; scan++)
    {
      int warn;
      int sp;
      int sn;
      int def;
      int mw;

      if (scan == 1)
        {
          usleep(2200000); /* age feature T */
          follow_fill(g_follow_grow, 10, 20, follow_alloc_grow);
          follow_fill(g_follow_flat, 10, 20, follow_alloc_flat);
          follow_fill(g_follow_recede, 10, 20, follow_alloc_recede);
          follow_fill(g_follow_vanish, 10, 20, follow_alloc_vanish);
        }
      else if (scan == 2)
        {
          follow_fill(g_follow_grow, 20, 30, follow_alloc_grow);
          follow_fill(g_follow_flat, 20, 30, follow_alloc_flat);
          follow_fill(g_follow_recede, 20, 30, follow_alloc_recede);
          follow_fill(g_follow_vanish, 20, 30, follow_alloc_vanish);
        }
      else if (scan == 3)
        {
          follow_fill(g_follow_grow, 30, 40, follow_alloc_grow);
          follow_free_range(g_follow_recede, 20, 30);
          follow_free_range(g_follow_vanish, 0, 30);
        }
      else if (scan == 4)
        {
          follow_fill(g_follow_grow, 40, 50, follow_alloc_grow);
          follow_free_range(g_follow_recede, 10, 20);
        }

      warn = mm_kfence_leak_scan();
      mm_kfence_leak_scan_stats(&sp, &sn, &def, &mw);
      attr_find(g_follow_grow, 0, 0, &grow);
      attr_find(g_follow_flat, 0, 0, &flat);
      attr_find(g_follow_recede, 0, 0, &recede);
      attr_find(g_follow_vanish, 0, 0, &vanish);
      printf("KFENCE LEAK FOLLOW scan%d warnings=%d shown_new=%d "
             "grow=%u flat=%u recede=%u vanish_found=%d\n",
             scan + 1, warn, sn, grow.count, flat.count,
             recede.count, vanish.found);

      ok = ok && warn == expect_warn[scan] &&
           sn == expect_shown[scan] &&
           grow.found && grow.count == expect_grow[scan] &&
           flat.found && flat.count == expect_flat[scan] &&
           recede.found && recede.count == expect_recede[scan];
      if (scan < 3)
        {
          ok = ok && vanish.found &&
               vanish.count == expect_flat[scan];
        }
      else
        {
          ok = ok && !vanish.found;
        }

      if (scan == 2)
        {
          ok = ok && grow.warned && flat.warned && recede.warned &&
               vanish.warned && grow.first_over != 0 &&
               grow.first_over == flat.first_over &&
               grow.first_over == recede.first_over &&
               grow.first_over == vanish.first_over;
        }
    }

  mm_kfence_leak_stop();
  ok = mm_kfence_leak_set_verbose(verbose) >= 0 && ok;
  follow_free_range(g_follow_grow, 0, KFENCE_FOLLOW_N);
  follow_free_range(g_follow_flat, 0, KFENCE_FOLLOW_N);
  follow_free_range(g_follow_recede, 0, KFENCE_FOLLOW_N);
  follow_free_range(g_follow_vanish, 0, KFENCE_FOLLOW_N);

  printf("KFENCE LEAK FOLLOW DONE groups=4 cross_scan=3 "
         "follow_scans=2 expect_offline=growing,flat,receding,"
         "insufficient verdict=%s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

#define KFENCE_BLIND2_MAX_GROUPS 16
#define KFENCE_BLIND2_MAX_SCANS 6
#define KFENCE_BLIND2_MAXN 128
#define KFENCE_BLIND2_NAME_MAX 24

#define KFENCE_BLIND2_ALLOC(idx, marker)                                  \
  static noinline_function FAR void *blind2_alloc_##idx(                  \
      size_t size)                                                        \
  {                                                                       \
    FAR unsigned char *p = malloc(size);                                  \
    if (p != NULL)                                                        \
      {                                                                   \
        p[0] = marker;                                                    \
        p[1] = (marker) ^ 0x5a;                                           \
      }                                                                   \
    return p;                                                             \
  }

KFENCE_BLIND2_ALLOC(0, 0xa0)
KFENCE_BLIND2_ALLOC(1, 0xa1)
KFENCE_BLIND2_ALLOC(2, 0xa2)
KFENCE_BLIND2_ALLOC(3, 0xa3)
KFENCE_BLIND2_ALLOC(4, 0xa4)
KFENCE_BLIND2_ALLOC(5, 0xa5)
KFENCE_BLIND2_ALLOC(6, 0xa6)
KFENCE_BLIND2_ALLOC(7, 0xa7)
KFENCE_BLIND2_ALLOC(8, 0xa8)
KFENCE_BLIND2_ALLOC(9, 0xa9)
KFENCE_BLIND2_ALLOC(10, 0xaa)
KFENCE_BLIND2_ALLOC(11, 0xab)
KFENCE_BLIND2_ALLOC(12, 0xac)
KFENCE_BLIND2_ALLOC(13, 0xad)
KFENCE_BLIND2_ALLOC(14, 0xae)
KFENCE_BLIND2_ALLOC(15, 0xaf)

typedef FAR void *(*blind2_alloc_fn)(size_t size);

static const blind2_alloc_fn
g_blind2_alloc[KFENCE_BLIND2_MAX_GROUPS] =
{
  blind2_alloc_0, blind2_alloc_1, blind2_alloc_2, blind2_alloc_3,
  blind2_alloc_4, blind2_alloc_5, blind2_alloc_6, blind2_alloc_7,
  blind2_alloc_8, blind2_alloc_9, blind2_alloc_10, blind2_alloc_11,
  blind2_alloc_12, blind2_alloc_13, blind2_alloc_14, blind2_alloc_15
};

struct blind2_group_s
{
  char name[KFENCE_BLIND2_NAME_MAX + 1];
  unsigned int size;
  unsigned int target[KFENCE_BLIND2_MAX_SCANS];
  unsigned int count;
  int first_warn_scan; /* first scan with score > 60, 0 = never */
  int shown_ever;
  int last_score;
  unsigned int last_count;
  unsigned long long last_bytes;
  int found_last;
};

static FAR void *g_blind2_ptr[KFENCE_BLIND2_MAX_GROUPS]
                         [KFENCE_BLIND2_MAXN];

static struct blind2_group_s
  g_blind2_staged[KFENCE_BLIND2_MAX_GROUPS];
static int g_blind2_staged_n;
static int g_blind2_staged_scans;

static FAR const char *const g_blind2_preset[] =
{
  "slow-leak:96:10,12,14,16,18",
  "burst-leak:128:4,24,28,32,36",
  "cache-stable:80:8,16,16,16,16",
  "periodic:112:12,20,8,20,8",
  "big-few:4096:2,4,6,8,10",
  "small-many:32:20,40,60,80,100",
  "release-lag:160:20,28,28,12,4",
  "partial-release:144:10,30,24,34,28",
  "cache-twostep:208:8,16,24,24,24",
  "single-static:176:1,1,1,1,1",
  "steady-pool:64:16,16,16,16,16",
  "fixed-backlog:240:6,12,18,24,30"
};

#define KFENCE_BLIND2_PRESET_N                                            \
  ((int)(sizeof(g_blind2_preset) / sizeof(g_blind2_preset[0])))

static int blind2_parse_uint(FAR const char **pp, unsigned int *out)
{
  FAR const char *p = *pp;
  unsigned int v = 0;
  int digits = 0;

  while (*p >= '0' && *p <= '9')
    {
      v = v * 10 + (unsigned int)(*p - '0');
      if (v > 100000)
        {
          return 0;
        }

      p++;
      digits++;
    }

  if (digits == 0)
    {
      return 0;
    }

  *pp = p;
  *out = v;
  return 1;
}

static int blind2_parse_spec(FAR const char *spec,
                             FAR struct blind2_group_s *g,
                             int *scans_out)
{
  FAR const char *p = spec;
  int n = 0;
  int scans = 0;
  int any = 0;

  memset(g, 0, sizeof(*g));
  g->last_score = -1;
  while (*p != ':' && *p != '\0')
    {
      char c = *p;

      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-'))
        {
          return 0;
        }

      if (n >= KFENCE_BLIND2_NAME_MAX)
        {
          return 0;
        }

      g->name[n++] = c;
      p++;
    }

  if (n == 0 || *p != ':')
    {
      return 0;
    }

  g->name[n] = '\0';
  p++;
  if (!blind2_parse_uint(&p, &g->size) || *p != ':' ||
      g->size < 16 || g->size > 8192)
    {
      return 0;
    }

  p++;
  for (; ; )
    {
      unsigned int t;

      if (scans >= KFENCE_BLIND2_MAX_SCANS ||
          !blind2_parse_uint(&p, &t) || t > KFENCE_BLIND2_MAXN)
        {
          return 0;
        }

      g->target[scans++] = t;
      any = any || t > 0;
      if (*p == ',')
        {
          p++;
          continue;
        }

      break;
    }

  if (*p != '\0' || scans < 2 || !any)
    {
      return 0;
    }

  *scans_out = scans;
  return 1;
}

static void blind2_free_all(void)
{
  int group;
  unsigned int i;

  for (group = 0; group < KFENCE_BLIND2_MAX_GROUPS; group++)
    {
      for (i = 0; i < KFENCE_BLIND2_MAXN; i++)
        {
          free(g_blind2_ptr[group][i]);
          g_blind2_ptr[group][i] = NULL;
        }
    }
}

static int blind2_adjust(int group, FAR struct blind2_group_s *g,
                         unsigned int target)
{
  unsigned int i;
  int ok = 1;

  if (g->count < target)
    {
      for (i = g->count; i < target; i++)
        {
          g_blind2_ptr[group][i] = g_blind2_alloc[group](g->size);
          ok = ok && g_blind2_ptr[group][i] != NULL;
        }
    }
  else
    {
      /* Free newest first: the oldest block stays the group
       * representative while count >= 1, so rep-address
       * attribution keeps working across partial releases.
       */

      for (i = target; i < g->count; i++)
        {
          free(g_blind2_ptr[group][i]);
          g_blind2_ptr[group][i] = NULL;
        }
    }

  g->count = target;
  return ok;
}

/* Parse and validate a batch of specs into out[].
 * want_scans > 0 pins the scan count (staged batches must
 * match the first staged batch).  Returns group count, or
 * -1 after printing the reason; out[] is then unusable
 * and the caller must add nothing (atomic batches).
 */

static int blind2_parse_batch(FAR const char *const *specs,
                              int nspecs, int want_scans,
                              FAR struct blind2_group_s *out,
                              int *scans_out)
{
  int scans = want_scans;
  int group;
  int i;

  for (group = 0; group < nspecs; group++)
    {
      int s = 0;

      if (!blind2_parse_spec(specs[group], &out[group], &s))
        {
          printf("KFENCE BLIND2 bad spec %s (want "
                 "name:size:t1,t2,... size 16..8192, "
                 "targets 0..%d, scans 2..%d)\n",
                 specs[group], KFENCE_BLIND2_MAXN,
                 KFENCE_BLIND2_MAX_SCANS);
          return -1;
        }

      if (scans == 0)
        {
          scans = s;
        }
      else if (s != scans)
        {
          printf("KFENCE BLIND2 spec %s has %d scans, "
                 "want %d like the first group\n",
                 specs[group], s, scans);
          return -1;
        }

      for (i = 0; i < group; i++)
        {
          if (strcmp(out[i].name, out[group].name) == 0)
            {
              printf("KFENCE BLIND2 duplicate name %s\n",
                     out[group].name);
              return -1;
            }
        }
    }

  *scans_out = scans;
  return nspecs;
}

static int blind2_execute(FAR struct blind2_group_s *groups,
                          int ngroups, int scans, int preset)
{
  static const int defaults[5] =
  {
    20, 30, 20, 30, 20
  };

  int w[5] =
  {
    0
  };

  int warned_groups = 0;
  int ok = 1;
  int group;
  int scan;
  int i;

  ok = mm_kfence_leak_get_weights(w) == 1 && ok;
  for (i = 0; i < 5; i++)
    {
      ok = ok && w[i] == defaults[i];
    }

  printf("KFENCE BLIND2 BEGIN groups=%d scans=%d preset=%d "
         "weights_frozen=%d/%d/%d/%d/%d threshold=60 "
         "labels=external "
         "accounting_only=1\n",
         ngroups, scans, preset,
         w[0], w[1], w[2], w[3], w[4]);
  for (group = 0; group < ngroups; group++)
    {
      printf("KFENCE BLIND2 SPEC group=%s size=%u targets=",
             groups[group].name, groups[group].size);
      for (scan = 0; scan < scans; scan++)
        {
          printf("%s%u", scan == 0 ? "" : ",",
                 groups[group].target[scan]);
        }

      printf("\n");
    }

  blind2_free_all();
  if (mm_kfence_leak_try_start(-1) < 0)
    {
      return EXIT_FAILURE;
    }

  for (scan = 0; scan < scans; scan++)
    {
      int warnings;

      if (scan == 1)
        {
          usleep(2200000); /* age feature T */
        }

      for (group = 0; group < ngroups; group++)
        {
          ok = blind2_adjust(group, &groups[group],
                             groups[group].target[scan]) && ok;
        }

      warnings = mm_kfence_leak_scan();
      for (group = 0; group < ngroups; group++)
        {
          FAR struct blind2_group_s *g = &groups[group];
          struct attr_group_s a;

          attr_find(g_blind2_ptr[group], 0, 0, &a);
          g->found_last = a.found;
          if (g->target[scan] == 0)
            {
              /* Fully released this round: group must be
               * gone; earlier warned_ever history stands.
               */

              ok = ok && !a.found;
              g->last_count = 0;
              g->last_bytes = 0;
              continue;
            }

          if (!a.found || a.count != g->target[scan])
            {
              ok = 0;
              printf("KFENCE BLIND2 scan%d group=%s found=%d "
                     "count=%u target=%u\n",
                     scan + 1, g->name, a.found, a.count,
                     g->target[scan]);
              continue;
            }

          g->last_score = a.score;
          g->last_count = a.count;
          g->last_bytes = a.bytes;
          if (a.score > 60 && g->first_warn_scan == 0)
            {
              g->first_warn_scan = scan + 1;
            }

          if (a.warned)
            {
              g->shown_ever = 1;
            }
        }

      printf("KFENCE BLIND2 scan%d warnings=%d\n",
             scan + 1, warnings);
    }

  mm_kfence_leak_stop();
  blind2_free_all();

  for (group = 0; group < ngroups; group++)
    {
      FAR struct blind2_group_s *g = &groups[group];

      warned_groups += g->first_warn_scan != 0;
      printf("KFENCE BLIND2 RESULT group=%s size=%u "
             "warned_ever=%d first_warn_scan=%d shown_ever=%d "
             "last_score=%d last_count=%u last_bytes=%llu\n",
             g->name, g->size, g->first_warn_scan != 0,
             g->first_warn_scan, g->shown_ever, g->last_score,
             g->last_count, g->last_bytes);
    }

  ok = mm_kfence_leak_get_weights(w) == 1 && ok;
  for (i = 0; i < 5; i++)
    {
      ok = ok && w[i] == defaults[i];
    }

  printf("KFENCE BLIND2 DONE groups=%d scans=%d preset=%d "
         "warned_groups=%d weights_frozen=1 "
         "accounting=%s verdict=%s\n",
         ngroups, scans, preset, warned_groups,
         ok ? "PASS" : "FAIL", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

static int kfence_blind2(int argc, FAR char *argv[])
{
  static struct blind2_group_s groups[KFENCE_BLIND2_MAX_GROUPS];
  int scans = 0;
  int ngroups;
  int group;
  int i;

  if (argc <= 2)
    {
      ngroups = blind2_parse_batch(g_blind2_preset,
                                   KFENCE_BLIND2_PRESET_N, 0,
                                   groups, &scans);
      if (ngroups < 0)
        {
          return 1;
        }

      return blind2_execute(groups, ngroups, scans, 1);
    }

  if (strcmp(argv[2], "clear") == 0)
    {
      if (argc != 3)
        {
          printf("usage: kfence blind2 clear\n");
          return 1;
        }

      g_blind2_staged_n = 0;
      g_blind2_staged_scans = 0;
      printf("KFENCE BLIND2 STAGED cleared=1 staged_total=0 "
             "verdict=OK\n");
      return 0;
    }

  if (strcmp(argv[2], "add") == 0)
    {
      int added;

      if (argc < 4)
        {
          printf("usage: kfence blind2 add "
                 "<name:size:t1,t2,...> [<spec> ...] "
                 "(keep each NSH line <= 75 chars, "
                 "2 groups per add)\n");
          return 1;
        }

      if (g_blind2_staged_n + (argc - 3) >
          KFENCE_BLIND2_MAX_GROUPS)
        {
          printf("KFENCE BLIND2 staged overflow: %d staged "
                 "+ %d new > %d max, nothing added\n",
                 g_blind2_staged_n, argc - 3,
                 KFENCE_BLIND2_MAX_GROUPS);
          return 1;
        }

      added = blind2_parse_batch(
                (FAR const char *const *)&argv[3], argc - 3,
                g_blind2_staged_scans, groups, &scans);
      if (added < 0)
        {
          printf("KFENCE BLIND2 STAGED added=0 "
                 "staged_total=%d verdict=FAIL\n",
                 g_blind2_staged_n);
          return 1;
        }

      for (group = 0; group < added; group++)
        {
          for (i = 0; i < g_blind2_staged_n; i++)
            {
              if (strcmp(g_blind2_staged[i].name,
                         groups[group].name) == 0)
                {
                  printf("KFENCE BLIND2 duplicate name %s "
                         "(already staged), "
                         "nothing added\n",
                         groups[group].name);
                  printf("KFENCE BLIND2 STAGED added=0 "
                         "staged_total=%d verdict=FAIL\n",
                         g_blind2_staged_n);
                  return 1;
                }
            }
        }

      for (group = 0; group < added; group++)
        {
          g_blind2_staged[g_blind2_staged_n++] = groups[group];
          printf("KFENCE BLIND2 STAGED group=%s size=%u "
                 "staged_total=%d\n",
                 groups[group].name, groups[group].size,
                 g_blind2_staged_n);
        }

      g_blind2_staged_scans = scans;
      printf("KFENCE BLIND2 STAGED added=%d staged_total=%d "
             "scans=%d verdict=OK\n",
             added, g_blind2_staged_n, scans);
      return 0;
    }

  if (strcmp(argv[2], "run") == 0)
    {
      int rc;

      if (argc != 3)
        {
          printf("usage: kfence blind2 run\n");
          return 1;
        }

      if (g_blind2_staged_n < 1)
        {
          printf("KFENCE BLIND2 nothing staged: add specs "
                 "first (kfence blind2 add <spec> "
                 "[<spec> ...])\n");
          return 1;
        }

      rc = blind2_execute(g_blind2_staged,
                          g_blind2_staged_n,
                          g_blind2_staged_scans, 0);
      g_blind2_staged_n = 0;
      g_blind2_staged_scans = 0;
      return rc;
    }

  ngroups = argc - 2;
  if (ngroups > KFENCE_BLIND2_MAX_GROUPS)
    {
      printf("usage: kfence blind2 "
             "[name:size:t1,t2,...] x1..%d "
             "(no args = preset %d groups; long spec "
             "lists: add/run staged form)\n",
             KFENCE_BLIND2_MAX_GROUPS, KFENCE_BLIND2_PRESET_N);
      return 1;
    }

  ngroups = blind2_parse_batch((FAR const char *const *)&argv[2],
                               ngroups, 0, groups, &scans);
  if (ngroups < 0)
    {
      return 1;
    }

  return blind2_execute(groups, ngroups, scans, 0);
}

#define RV_SPAN  5
#define RV_LONG  20
#define RV_DEMOS 6

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* Application-side exercises for an idle scanner. All state belongs to
 * the test command. Only the application knows the declared capacity,
 * owner and deadlines. Receipts in the examples are simulated.
 */

struct rt_life_s
{
  uint8_t n;
  uint16_t gen[31];
};

struct rt_terms_s
{
  uint8_t who[31];
  uint8_t limit[31];
};

struct rt_reply_s
{
  uint8_t lag;
  uint8_t n;
  uint16_t ids[31];
};

struct rt_evidence_s
{
  struct rt_life_s prev;
  struct rt_terms_s terms;
  uint8_t since[31];
  uint8_t yes[31];
  uint8_t no[31];
  unsigned int valid;
  unsigned int stale;
  unsigned int exact;
  unsigned int twice;
  unsigned int sustained;
  unsigned int clash;
};

struct rt_rank_s
{
  unsigned int tick;
  unsigned int cap;
  unsigned int lease;
  unsigned int start;
  unsigned int invalid;
  unsigned int gap;
  unsigned int level;
  unsigned int pressure;
  unsigned int available;
  unsigned int last_primary;
  unsigned int last_seen;
};

struct rt_result_s
{
  unsigned int due;
  unsigned int age;
};

struct rt_call_s
{
  CODE int (*fetch)(FAR void *, FAR struct rt_result_s *);
  FAR void *ctx;
  struct rt_result_s reply;
  unsigned int asked;
  unsigned int got;
};

struct rt_alarm_s
{
  struct rt_rank_s rank;
  unsigned int first;
  unsigned int confirm;
  unsigned int last;
  unsigned int clear;
  unsigned int retry;
  unsigned int asked;
  unsigned int got;
  unsigned int count[7];
};

struct rt_row_s
{
  unsigned int first;
  unsigned int confirm;
  unsigned int asked;
  unsigned int got;
  unsigned int emit;
  unsigned int valid;
  unsigned int stale;
  unsigned int exact;
  unsigned int twice;
  unsigned int sustained;
  unsigned int clash;
};

struct rt_frame_s
{
  struct rt_life_s life;
  struct rt_terms_s terms;
  struct rt_reply_s primary;
  struct rt_reply_s probe;
  unsigned int work;
  unsigned int cache;
  unsigned int cap;
  unsigned int up;
  unsigned int events;
  unsigned int lease;
  unsigned int quality;
  unsigned int probe_ok;
};

struct rt_rules_s
{
  struct rt_alarm_s business;
  struct rt_evidence_s evidence;
  unsigned int crossed;
};

struct rt_window_s
{
  struct rt_life_s prev;
  struct rt_life_s history[6]; /* Previous frames */
  struct rt_rules_s current;
  struct rt_rules_s scratch;
};

struct rt_request_s
{
  FAR const struct rt_window_s *state;
  FAR const struct rt_frame_s *frame;
  unsigned int t;
  unsigned int calls;
  unsigned int invalid;
};

/* All sizeable state is owned by one invocation, outside the epoch.
 * No static object database or allocation hot-path callback is added.
 */

struct rt_session_s
{
  struct rt_window_s state;
  struct rt_frame_s frame;
  struct mm_kfence_leak_observation_s group;
  struct rt_row_s row;
  struct rt_reply_s delayed;
  FAR void *ptrs[31];
  unsigned int ids[31];
  unsigned int next;
  unsigned int n;
};

struct rv_state_s
{
  unsigned int live[RV_SPAN];
  unsigned int len;
  unsigned int first;
  unsigned int support;
  unsigned int active;
  unsigned int peak;
  unsigned int emitted;
  unsigned int review_peak;
  unsigned int pending;
  FAR const char *status;
};

struct rv_lease_s
{
  uintptr_t addr;
  unsigned int seq;
  unsigned int owner;
  unsigned int revision;
  unsigned int due;
  unsigned int first_due;
  int valid;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct rv_state_s g_rv[KFENCE_BLIND2_MAX_GROUPS];

/****************************************************************************
 * Inline Functions
 ****************************************************************************/

/* State applies to one observation window of no more than seven scans.
 * A generation number identifies an allocation lifetime, not an address.
 */

static int rt_position(FAR const struct rt_life_s *a, unsigned int id)
{
  unsigned int k;

  for (k = 0; k < a->n; k++)
    {
      if (a->gen[k] == id)
        {
          return k;
        }
    }

  return -1;
}

static int rt_once(FAR void *arg, FAR unsigned int *value);
static int runtime_probe(FAR void *arg, FAR struct rt_result_s *out);

static void rt_rank(FAR struct rt_rank_s *s, unsigned int round,
                    unsigned int raw, FAR const struct rt_frame_s *f,
                    FAR struct rt_call_s *call)
{
  unsigned int work = f->work;
  unsigned int cache = f->cache;
  unsigned int cap = f->cap;
  unsigned int due_live = f->primary.n;
  unsigned int up = f->up;
  unsigned int events = f->events;
  unsigned int lease = f->lease;
  unsigned int quality = f->quality;
  unsigned int rank = raw ? 1u : 0u;
  unsigned int grace;
  unsigned int need;
  unsigned int second = 0;
  unsigned int seen;
  unsigned int primary;

  if (!s->tick)
    {
      s->cap = cap;
      s->lease = lease;
    }

  if (!round || round != s->tick + 1 ||
      s->cap != cap || s->lease != lease || lease > 1 || up > 1 ||
      (cap != 4 && cap != 8 && cap != 12) ||
      work > 31 || cache > 31 || work + cache > 31)
    {
      s->invalid = 1;
    }

  s->tick = round;
  s->pressure = 0;
  s->available = 0;
  if (s->invalid)
    {
      rank = raw ? 2u : 0u;
    }
  else
    {
      if (!s->start && (work > 16 || cache > cap))
        {
          s->start = round;
        }

      grace = lease && s->start && round - s->start < 2;
      s->pressure = work > (grace ? 20u : 16u) ||
                    cache > cap + (grace ? cap / 4 : 0);
      if (quality > 2 || (quality == 2 && !up) ||
          due_live > work + cache)
        {
          quality = 0;
        }

      if (quality == 2)
        {
          s->gap = 0;
        }
      else if (!quality || (!up && events > 8))
        {
          s->gap = 1;
        }

      primary = quality && due_live;

      /* A closing audit at tick 5 and two bounded follow-ups. No peeking
       * at the second source before deciding whether to request it.
       */

      need = s->pressure || primary || s->gap || s->last_primary ||
             (s->level < 2 && (raw || (round >= 5 && round <= 7)));
      if (need)
        {
          if (rt_once(call, &second) == 1 && second <= work + cache)
            {
              s->available = 1;
              s->gap = 0;
            }
        }

      /* Do not promote a past threshold crossing just because a channel
       * went away. A second read returning zero disputes a single primary
       * report. Repeated primary reports remain worth investigating.
       */

      seen = s->available ? second != 0 : primary;
      if (seen)
        {
          rank = s->last_seen && (quality == 2 || s->available) ? 3u : 2u;
        }
      else if (primary && s->last_primary)
        {
          rank = 2;
        }
      else if (s->gap && raw && s->pressure)
        {
          rank = 2;
        }
      else if (s->gap || primary || s->pressure)
        {
          rank = 1;
        }

      s->last_primary = primary;
      s->last_seen = seen;
    }

  if (rank > s->level)
    {
      s->level = rank;
    }
}

/* Read the secondary source at most once per scan and never
 * backdate an alert to the capture time of a delayed receipt.
 */

static int rt_once(FAR void *arg, FAR unsigned int *value)
{
  FAR struct rt_call_s *c = arg;

  if (!c->asked && c->fetch)
    {
      c->asked = 1;
      c->got = c->fetch(c->ctx, &c->reply) == 1;
    }

  *value = c->got ? c->reply.due : 0;
  return c->got;
}

static int rt_signal(FAR struct rt_alarm_s *s, unsigned int t,
                     unsigned int raw, FAR struct rt_request_s *request)
{
  FAR const struct rt_frame_s *f = request->frame;
  unsigned int work = f->work;
  unsigned int cache = f->cache;
  unsigned int up = f->up;
  unsigned int quality = f->quality;
  unsigned int age = f->primary.lag;
  unsigned int due = f->primary.n;
  struct rt_call_s call;
  unsigned int primary = 0;
  unsigned int second = 0;
  unsigned int extra = 0;
  unsigned int latest;
  unsigned int yes;
  unsigned int no;
  unsigned int disagreement;
  unsigned int confirm = 0;
  unsigned int added = 0;
  unsigned int at;

  memset(&call, 0, sizeof(call));
  call.fetch = runtime_probe;
  call.ctx = request;

  if (!s || !t || t > 7 || t != s->rank.tick + 1)
    {
      return 0;
    }

  rt_rank(&s->rank, t, raw, f, &call);
  if (s->rank.level >= 2 && !s->first)
    {
      s->first = t;
    }

  if (s->rank.invalid)
    {
      return 1;
    }

  s->count[t - 1] = work + cache;
  if (quality && quality <= 2 && (quality != 2 || up) &&
      age < t && due <= work + cache && due <= s->count[t - age - 1])
    {
      primary = t - age;
    }

  if (!call.asked && !s->confirm && (s->retry || s->first ||
      (primary < t && (raw || t == 5))))
    {
      rt_once(&call, &extra);
    }

  s->asked = call.asked;
  s->got = call.got;
  if (call.got && call.reply.age < t &&
      call.reply.due <= work + cache &&
      call.reply.due <= s->count[t - call.reply.age - 1])
    {
      second = t - call.reply.age;
      extra = call.reply.due;
    }

  /* Opposing reports of the same stamp are left unresolved.
   * Two messages from one stamp supply at most one vote.
   */

  disagreement = primary && second && (!!due != !!extra);
  latest = primary > second ? primary : second;
  for (at = 1; at <= t; at++)
    {
      yes = (primary == at && due) || (second == at && extra);
      no = (primary == at && !due) || (second == at && !extra);
      if (yes == no || at <= s->clear || at <= s->last)
        {
          continue;
        }

      if (no)
        {
          s->clear = at;
          s->last = 0;
          continue;
        }

      if (s->last && at - s->last <= 2 && at == latest && t - at <= 1)
        {
          confirm = 1;
        }

      s->last = at;
    }

  added = primary == t && due && quality == 2 && second &&
          second < t && !extra;
  if (!s->first && (added || confirm))
    {
      s->first = t;
    }

  if (!s->confirm && confirm)
    {
      s->confirm = t;
    }

  s->retry = disagreement || (primary && due) || (second && extra);
  return 1;
}

/* Both auxiliary checks concern the current contract only. Reject
 * receipts captured before an ownership or deadline change. Multiple
 * messages for the same capture count as one vote. A contradiction can
 * change the current grade, but never the first alarm timestamp.
 */

static void rt_evidence(FAR struct rt_evidence_s *s, unsigned int t,
                        FAR const struct rt_frame_s *f, bool got)
{
  FAR const struct rt_life_s *a = &f->life;
  FAR const struct rt_terms_s *c = &f->terms;
  FAR const struct rt_reply_s *rr[2];
  struct rt_evidence_s q;
  unsigned int i;
  unsigned int j;
  unsigned int k;

  memset(&q, 0, sizeof(q));
  q.prev = *a;
  q.terms = *c;
  rr[0] = f->quality ? &f->primary : NULL;
  rr[1] = got ? &f->probe : NULL;

  for (i = 0; i < a->n; i++)
    {
      unsigned int id = a->gen[i];
      unsigned int end = c->limit[i];
      unsigned int votes = 0;
      int at = rt_position(&s->prev, id);

      q.since[i] = t;
      if (at >= 0 && c->who[i] == s->terms.who[at] &&
          end == s->terms.limit[at])
        {
          q.since[i] = s->since[at];
          q.yes[i] = s->yes[at];
          q.no[i] = s->no[at];
        }

      if (!end || end > t)
        {
          continue;
        }

      for (k = 0; k < 2; k++)
        {
          FAR const struct rt_reply_s *r = rr[k];
          unsigned int stamp;

          if (!r)
            {
              continue;
            }

          stamp = t - r->lag;
          if (stamp < q.since[i] || stamp < end)
            {
              continue;
            }

          for (j = 0; j < r->n && r->ids[j] != id; j++)
            {
            }

          if (j < r->n)
            {
              q.yes[i] |= 1u << (stamp - 1);
            }
          else if (k || f->quality == 2)
            {
              q.no[i] |= 1u << (stamp - 1);
            }
        }

      for (j = 0; j < t; j++)
        {
          if (q.no[i] & (1u << j))
            {
              votes = 0;
            }
          else if (q.yes[i] & (1u << j))
            {
              votes++;
            }
        }

      q.clash += (q.no[i] & q.yes[i]) != 0;
      q.exact += votes >= 1;
      q.twice += votes >= 2;
      q.sustained += t > end && q.since[i] <= end && !q.no[i];
    }

  /* Include receipts for retired objects in the stale count. */

  for (k = 0; k < 2; k++)
    {
      FAR const struct rt_reply_s *r = rr[k];

      if (r)
        {
          unsigned int stamp = t - r->lag;

          for (j = 0; j < r->n; j++)
            {
              int at = rt_position(a, r->ids[j]);

              if (at < 0 || q.since[at] > stamp)
                {
                  q.stale++;
                }
              else if (c->limit[at] && stamp >= c->limit[at])
                {
                  q.valid++;
                }
            }
        }
    }

  *s = q;
}

/* A nonzero lag identifies an earlier capture, even if ownership or
 * membership has changed since then. Observers decide current validity.
 */

static int runtime_source(FAR const struct rt_window_s *s, unsigned int t,
                          FAR const struct rt_frame_s *f,
                          FAR const struct rt_reply_s *r)
{
  FAR const struct rt_life_s *source;
  unsigned int i;
  unsigned int j;

  if (r->lag >= t || r->n > 31)
    {
      return 0;
    }

  source = r->lag ? &s->history[t - 1 - r->lag] : &f->life;
  for (i = 0; i < r->n; ++i)
    {
      if (!r->ids[i] || rt_position(source, r->ids[i]) < 0)
        {
          return 0;
        }

      for (j = 0; j < i; ++j)
        {
          if (r->ids[j] == r->ids[i])
            {
              return 0;
            }
        }
    }

  return 1;
}

/* Only the decision rule may request a second reading. Ignore all
 * fields of unavailable or unrequested receipts, even counts and ages.
 */

static int runtime_probe(FAR void *arg, FAR struct rt_result_s *out)
{
  FAR struct rt_request_s *q = arg;
  FAR const struct rt_frame_s *f = q->frame;

  if (++q->calls > 1 || f->probe_ok > 1)
    {
      q->invalid = 1;
      return 0;
    }

  if (!f->probe_ok)
    {
      return 0;
    }

  if (!runtime_source(q->state, q->t, f, &f->probe))
    {
      q->invalid = 1;
      return 0;
    }

  out->due = f->probe.n;
  out->age = f->probe.lag;
  return 1;
}

static int runtime_declared(FAR const struct rt_window_s *s, unsigned int t,
                            FAR const struct rt_frame_s *f)
{
  FAR const struct rt_rank_s *prior = &s->current.business.rank;
  unsigned int i;
  unsigned int j;

  if (!t || t > 7 || t != prior->tick + 1 ||
      !f->life.n || f->life.n > 31 ||
      f->work > 31 || f->cache > 31 ||
      f->work + f->cache != f->life.n ||
      (f->cap != 4 && f->cap != 8 && f->cap != 12) ||
      f->lease > 1 || f->up > 1 || f->events > 15 ||
      f->quality > 2 || (!f->up && f->quality == 2) ||
      (t > 1 && (f->cap != prior->cap || f->lease != prior->lease)) ||
      (!f->quality && (f->primary.n || f->primary.lag)))
    {
      return 0;
    }

  for (i = 0; i < f->life.n; ++i)
    {
      unsigned int id = f->life.gen[i];

      if (!id || !f->terms.who[i] || f->terms.limit[i] > 15 ||
          rt_position(&f->life, id) != (int)i)
        {
          return 0;
        }

      if (rt_position(&s->prev, id) < 0)
        {
          for (j = 0; j + 2 < t; ++j)
            {
              if (rt_position(&s->history[j], id) >= 0)
                {
                  return 0; /* Retired lifetime cannot return */
                }
            }
        }
    }

  return runtime_source(s, t, f, &f->primary);
}

/* 1 = accepted, 0 = missing declaration (use ordinary scan only),
 * -1 = rejected. On 0/-1 output and committed state are unchanged.
 * After an omitted scan start a fresh window before resuming observation.
 */

static int runtime_step(FAR struct rt_window_s *s, unsigned int t, int score,
                        FAR const struct rt_frame_s *f,
                        FAR struct rt_row_s *out)
{
  struct rt_request_s request;
  FAR struct rt_rules_s *next;
  FAR struct rt_alarm_s *e;
  int result = -1;

  if (!s || !out || score < 0)
    {
      return -1;
    }

  if (!f)
    {
      return 0;
    }

  if (!runtime_declared(s, t, f))
    {
      return -1;
    }

  memset(&request, 0, sizeof(request));
  request.state = s;
  request.frame = f;
  request.t = t;
  next = &s->scratch;
  *next = s->current;
  e = &next->business;
  next->crossed |= score > 60;

  if (!rt_signal(e, t, next->crossed, &request) ||
      e->rank.invalid || request.invalid || request.calls != e->asked)
    {
      goto done;
    }

  rt_evidence(&next->evidence, t, f, e->got);
  out->first = e->first;
  out->emit = e->first == t;
  out->confirm = e->confirm;
  out->asked = e->asked;
  out->got = e->got;
  out->valid = next->evidence.valid;
  out->stale = next->evidence.stale;
  out->exact = next->evidence.exact;
  out->twice = next->evidence.twice;
  out->sustained = next->evidence.sustained;
  out->clash = next->evidence.clash;
  s->current = *next;
  s->prev = f->life;
  if (t < 7)
    {
      s->history[t - 1] = f->life;
    }

  result = 1;

done:
  memset(next, 0, sizeof(*next));
  return result;
}

static int rv_complete(unsigned int dropped, unsigned int sampled)
{
  unsigned int d;
  unsigned int s;

  mm_kfence_perf_stats(NULL, &d, &s, NULL, NULL);
  return d == dropped && s == sampled;
}

static int rv_weights(void)
{
  int weights[5];
  static const int expect[5] =
  {
    20, 30, 20, 30, 20
  };

  return CONFIG_MM_KFENCE_LEAK_THRESHOLD == 60 &&
         CONFIG_MM_KFENCE_LEAK_AGE_MS == 2000 &&
         mm_kfence_leak_get_weights(weights) == 1 &&
         memcmp(weights, expect, sizeof(weights)) == 0;
}

/* SIM writes NSH stdout via the UART queue, while the scanner writes
 * directly to syslog.  Drain both stdio and the queued UART bytes before
 * scan/stop so a synchronous kernel message cannot split a STEP line.
 * This observer is intended for a foreground NSH terminal.
 */

static int rv_sync_output(void)
{
  if (fflush(stdout) != 0 || ferror(stdout) ||
      (isatty(STDOUT_FILENO) && tcdrain(STDOUT_FILENO) < 0))
    {
      return 0;
    }

  return 1;
}

/* Query count, scores, flags and identity in one locked copy per group.
 * Reject changes of epoch or scan number across copies. Group order and
 * object size alone are not identities. The driver retains all live
 * objects until it has matched the representative.
 */

static bool rt_lookup(FAR void **objects, unsigned int n, unsigned int size,
                      unsigned int scan, FAR unsigned int *epoch,
                      FAR struct mm_kfence_leak_observation_s *out)
{
  struct mm_kfence_leak_observation_s v;
  int groups = 1;
  int i;
  unsigned int j;
  bool found = false;

  memset(out, 0, sizeof(*out));
  if (!n)
    {
      return true;
    }

  for (i = 0; i < groups; i++)
    {
      int total = mm_kfence_leak_observe_group(i, &v);

      if (total <= i || (i && total != groups) || v.scan_seq != scan ||
          (*epoch && v.epoch != *epoch))
        {
          return false;
        }

      *epoch = v.epoch;
      groups = total;
      if (v.pid != (int)getpid())
        {
          continue;
        }

      for (j = 0; j < n; j++)
        {
          if (objects[j] == v.rep_mem)
            {
              if (found || !v.rep_mem || !v.site_pc || v.rep_size != size ||
                  v.count != n || v.bytes != (uint64_t)n * size ||
                  (v.current_feats & ~31) != 0 ||
                  v.current_score > v.retained_score)
                {
                  return false;
                }

              *out = v;
              found = true;
            }
        }
    }

  return found;
}

static int rt_resize(FAR struct rt_session_s *p, unsigned int wanted)
{
  while (p->n > wanted)
    {
      free(p->ptrs[--p->n]);
      p->ptrs[p->n] = NULL;
    }

  while (p->n < wanted)
    {
      FAR void *obj = g_blind2_alloc[0](64);

      if (!obj)
        {
          return 0;
        }

      p->ptrs[p->n] = obj;
      p->ids[p->n++] = ++p->next;
    }

  return 1;
}

/* Application-supplied contract. For this bounded-cache example, each
 * occupied slot above cap is due immediately. A return to a lower count
 * retires the newest generations. A later allocation gets a fresh ID.
 */

static void rt_cache(FAR struct rt_session_s *p, unsigned int cap,
                     unsigned int t)
{
  FAR struct rt_frame_s *f = &p->frame;
  unsigned int i;

  f->life.n = p->n;
  f->cache = p->n;
  f->cap = cap;
  f->quality = 2;
  f->up = 1;
  for (i = 0; i < p->n; i++)
    {
      f->life.gen[i] = p->ids[i];
      f->terms.who[i] = 1;
      if (i >= cap)
        {
          f->terms.limit[i] = i < p->state.prev.n ?
            p->state.current.evidence.terms.limit[i] : t;
          f->primary.ids[f->primary.n++] = p->ids[i];
        }
    }
}

/* Model one delayed receipt. The allocation survives an owner transfer.
 * Capture at round 3, deliver at round 4 after renewal. No second source.
 */

static void rt_transfer(FAR struct rt_session_s *p, unsigned int t)
{
  FAR struct rt_frame_s *f = &p->frame;

  f->cap = 4;
  f->work = 1;
  f->life.n = 1;
  f->life.gen[0] = p->ids[0];
  f->terms.who[0] = t < 4 ? 3 : 4;
  f->terms.limit[0] = t < 4 ? 2 : 5;
  f->up = t == 1 || t == 4;
  f->quality = f->up ? 2 : 0;
  if (t == 3)
    {
      p->delayed.n = 1;
      p->delayed.ids[0] = f->life.gen[0];
    }
  else if (t == 4)
    {
      f->primary = p->delayed;
      f->primary.lag = 1;
    }
}

static int rt_parse(FAR const char *capstr, FAR const char *list,
                    FAR unsigned int *cap, FAR unsigned int *counts,
                    FAR unsigned int *rounds)
{
  *rounds = 0;
  if (!blind2_parse_uint(&capstr, cap) || *capstr ||
      (*cap != 4 && *cap != 8 && *cap != 12))
    {
      return 0;
    }

  for (; ; )
    {
      unsigned int n;

      if (*rounds == 7 || !blind2_parse_uint(&list, &n) || n < 1 || n > 31)
        {
          return 0;
        }

      counts[(*rounds)++] = n;
      if (!*list)
        {
          return 1;
        }

      if (*list++ != ',')
        {
          return 0;
        }
    }
}

static int rt_run(int argc, FAR char **argv, int demo)
{
  unsigned int counts[7] =
  {
    1, 1, 1, 1
  };

  unsigned int rounds = 4;
  unsigned int cap = 4;
  unsigned int t;
  unsigned int emitted = 0;
  unsigned int raw = 0;
  unsigned int epoch = 0;
  unsigned int dropped;
  unsigned int sampled;
  unsigned int reports;
  int ok;
  FAR struct rt_session_s *p;

  if (mm_kfence_leak_is_active() || g_scope.active)
    {
      puts("RT BUSY active scan preserved");
      return 1;
    }

  if (!demo && argc == 2)
    {
      puts("RT FALLBACK undeclared: run leak-demo only");
      return -ENODATA;
    }

  if ((demo && argc != 2) ||
      (!demo && (argc != 4 ||
       !rt_parse(argv[2], argv[3], &cap, counts, &rounds))))
    {
      puts("RT REJECT use kfence enhanced 4 1,2,5,6 or enhanced-demo");
      return 1;
    }

  if (!rv_weights())
    {
      puts("RT REJECT expected default scan parameters");
      return EXIT_FAILURE;
    }

  p = calloc(1, sizeof(*p));
  if (!p)
    {
      puts("RT UNAVAILABLE no session memory");
      return 1;
    }

  p->next = demo ? 10 : 0;
  printf("RT BEGIN mode=%s cap=%u rounds=%u session_bytes=%u\n",
         demo ? "transfer" : "cache", cap, rounds, (unsigned int)sizeof(*p));

  reports = mm_kfence_report_seq();
  mm_kfence_perf_stats(NULL, &dropped, &sampled, NULL, NULL);
  ok = mm_kfence_leak_try_start((int)getpid()) == 0;
  if (!ok)
    {
      puts("RT UNAVAILABLE could not start an exclusive scan");
      free(p);
      return 1;
    }

  for (t = 1; t <= rounds; t++)
    {
      FAR struct rt_row_s *row = &p->row;
      FAR struct rt_frame_s *f = &p->frame;

      if ((t == 2 && usleep(2200000) != 0) ||
          !rt_resize(p, counts[t - 1]))
        {
          ok = 0;
          break;
        }

      memset(f, 0, sizeof(*f));
      if (demo)
        {
          rt_transfer(p, t);
        }
      else
        {
          rt_cache(p, cap, t);
        }

      if (!rv_sync_output() || mm_kfence_leak_scan() < 0 ||
          !rv_complete(dropped, sampled) ||
          !rt_lookup(p->ptrs, p->n, 64, t, &epoch, &p->group) ||
          runtime_step(&p->state, t, p->group.current_score, f, row) != 1)
        {
          printf("RT INCOMPLETE t=%u check coverage and contract\n", t);
          ok = 0;
          break;
        }

      if (p->group.current_score > 60 && !raw)
        {
          raw = t;
        }

      emitted += row->emit;
      printf("RT SCAN t=%u objects=%u bytes=%llu score=%d raw_first=%u\n",
             t, p->n, p->group.bytes, p->group.current_score, raw);
      if (demo)
        {
          printf("RT OWNER gen=%u owner=%u due=%u up=%u lag=%u\n",
                 f->life.gen[0], f->terms.who[0], f->terms.limit[0],
                 f->up, f->primary.lag);
        }

      printf("RT ALARM first=%u emit=%u confirm=%u asked=%u got=%u\n",
             row->first, row->emit, row->confirm, row->asked, row->got);
      printf("RT PROOF valid=%u stale=%u sustained=%u "
             "twice=%u clash=%u exact=%u\n",
             row->valid, row->stale, row->sustained, row->twice, row->clash,
             row->exact);

      if (demo && (raw || (t < 4 && row->first) ||
          (t == 3 && row->sustained != 1) ||
          (t == 4 && (row->first != 4 || !row->emit || !row->asked ||
                      row->got || row->valid || row->stale != 1))))
        {
          ok = 0;
          break;
        }
    }

  if (!rv_sync_output())
    {
      ok = 0;
    }

  if (mm_kfence_leak_stop() < 0 || emitted != !!p->row.first)
    {
      ok = 0;
    }

  rt_resize(p, 0);
  ok = ok && rv_weights() && reports == mm_kfence_report_seq();
  printf("RT END mode=%s raw_first=%u first=%u emits=%u cleanup=%u "
         "verdict=%s\n", demo ? "transfer" : "cache", raw, p->row.first,
         emitted, p->n, ok ? "PASS" : "FAIL");
  free(p);
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* All inputs here are measured live counts, each bounded by 128.
 * No targets, group names or class labels enter this causal rule.
 * Object and byte trends are equivalent for fixed-size groups.
 */

static void rv_step(FAR struct rv_state_s *s, unsigned int t,
                    unsigned int count, int score, int shown)
{
  FAR unsigned int *v = s->live;
  int a;
  int b;
  int c;
  int d;
  int cycles;
  int growth;

  if (score > 60)
    {
      if (s->first == 0)
        {
          s->first = t;
        }

      s->active = 1;
    }

  s->emitted |= shown != 0;
  if (count == 0)
    {
      /* Only the driver can attest that it emptied this group.
       * A missing live representative is an error, never a release.
       */

      s->len = 0;
      s->active = 0;
      s->peak = 0;
      s->status = "driver_empty";
      return;
    }

  if (count > s->peak)
    {
      s->peak = count;
    }

  if (s->len == RV_SPAN)
    {
      memmove(v, v + 1, (RV_SPAN - 1) * sizeof(*v));
      s->len--;
    }

  v[s->len++] = count;
  s->status = s->active ? "watch" : "unconfirmed";
  if (s->len < RV_SPAN)
    {
      return;
    }

  a = (int)v[1] - (int)v[0];
  b = (int)v[2] - (int)v[1];
  c = (int)v[3] - (int)v[2];
  d = (int)v[4] - (int)v[3];

  /* Both peaks and troughs must rise. A bounded sawtooth with
   * identical peaks or identical troughs is insufficient.
   */

  cycles = a * b < 0 && b * c < 0 && c * d < 0 &&
           v[2] > v[0] && v[3] > v[1] && v[4] > v[2];
  growth = a + b > 0 && c + d > 0 &&
           2 * (c + d) >= abs(c) + abs(d);
  if (cycles || growth)
    {
      if (s->support == 0)
        {
          s->support = t;
        }

      s->active = 1;
      s->status = cycles ? "rising_cycles" : "growth";
    }
  else if (score <= 60 && c <= 0 && d <= 0)
    {
      s->active = 0;
      s->status = c < 0 || d < 0 ? "receding" : "plateau";
    }
  else if (score <= 60 && d < 0 && 2 * count <= s->peak)
    {
      s->active = 0;
      s->status = "receding";
    }
}

/* Active review and original alarm timestamps remain independent.
 * A quiet plateau is insufficient to dismiss a prior signal. Queue it
 * for inspection until the live count halves from this episode's peak
 * or the driver verifies an empty group. Never infer ownership here.
 */

static FAR const char *rv_priority(FAR struct rv_state_s *s,
                                   unsigned int count, int score)
{
  int fresh = score > 60 || strcmp(s->status, "growth") == 0 ||
              strcmp(s->status, "rising_cycles") == 0;

  /* A carried high state may outlast a large release. Retire the
   * queue peak even then. Only a fresh signal can arm another episode.
   * Do not alter the first report or the independent high bit.
   */

  if (count == 0 || 2 * count <= s->review_peak)
    {
      s->review_peak = 0;
    }

  if ((fresh || s->review_peak != 0) && count > s->review_peak)
    {
      s->review_peak = count;
    }

  s->pending = !s->active && s->review_peak != 0;
  return s->active ? "high" : s->pending ? "pending" : "low";
}

static unsigned int rv_demo(int group, unsigned int t)
{
  switch (group)
    {
      case 0:
        return t + 2;
      case 1:
        return t < 4 ? t * 4 : 12;
      case 2:
        return 3 + t + ((t & 1) ? 0 : 7);
      case 3:
        return t < 11 ? t * 2 : (t < 16 ? 20 : 20 - (t - 15) * 3);
      case 4:
        return (t & 1) ? 6 : 18;
      default:
        {
          static const unsigned int episode[] =
          {
            3, 5, 20, 2, 4, 7, 6
          };

          return t <= 7 ? episode[t - 1] : 6;
        }
    }
}

static int rv_demo_ok(void)
{
  return g_rv[0].active && g_rv[0].first == 3 &&
         g_rv[1].first == 3 && !g_rv[1].active &&
         g_rv[1].pending &&
         g_rv[2].support == 5 && !g_rv[2].first && g_rv[2].active &&
         g_rv[3].first == 3 && !g_rv[3].active &&
         !g_rv[3].pending &&
         !g_rv[4].support && !g_rv[4].active && !g_rv[4].pending &&
         g_rv[5].first == 3 && g_rv[5].pending &&
         g_rv[5].review_peak == 7;
}

static int rv_run(int demo)
{
  static struct blind2_group_s example[RV_DEMOS];
  FAR struct blind2_group_s *groups = demo ? example : g_blind2_staged;
  unsigned int dropped;
  unsigned int sampled;
  unsigned int reports;
  unsigned int scans = demo ? RV_LONG : (unsigned int)g_blind2_staged_scans;
  unsigned int t;
  unsigned int epoch = 0;
  int n = demo ? RV_DEMOS : g_blind2_staged_n;
  int k;
  int ok = 1;

  if (n <= 0 || n > KFENCE_BLIND2_MAX_GROUPS || scans < RV_SPAN ||
      (!demo && scans > KFENCE_BLIND2_MAX_SCANS) || !rv_weights())
    {
      puts("REVIEW REJECT use default settings and 5-6 staged scans");
      return 1;
    }

  if (demo)
    {
      memset(example, 0, sizeof(example));
      for (k = 0; k < n; k++)
        {
          snprintf(example[k].name, sizeof(example[k].name), "demo%d", k);
          example[k].size = 96;
        }
    }

  reports = mm_kfence_report_seq();
  mm_kfence_perf_stats(NULL, &dropped, &sampled, NULL, NULL);
  if (mm_kfence_leak_try_start((int)getpid()) < 0)
    {
      return 1;
    }

  memset(g_rv, 0, sizeof(g_rv));
  blind2_free_all();
  printf("REVIEW BEGIN groups=%d scans=%u window=5 demo=%d\n",
         n, scans, demo);
  for (t = 1; ok && t <= scans; t++)
    {
      int warnings;
      int over = 0;

      if (t == 2 && usleep(2200000) != 0)
        {
          ok = 0;
          break;
        }

      for (k = 0; k < n; k++)
        {
          unsigned int target = demo ? rv_demo(k, t) :
                                groups[k].target[t - 1];

          if (!blind2_adjust(k, &groups[k], target))
            {
              ok = 0;
              break;
            }
        }

      if (!ok || !rv_complete(dropped, sampled) || !rv_sync_output())
        {
          ok = 0;
          break;
        }

      warnings = mm_kfence_leak_scan();
      for (k = 0; k < n; k++)
        {
          FAR struct blind2_group_s *g = &groups[k];
          FAR struct rv_state_s *s = &g_rv[k];
          struct mm_kfence_leak_observation_s a;
          FAR const char *priority;
          int features;
          int raw;

          if (warnings < 0 ||
              !rt_lookup(g_blind2_ptr[k], g->count, g->size, t, &epoch, &a))
            {
              ok = 0;
              break;
            }

          features = a.current_feats;
          raw = a.current_score;

          /* The scan counts effective warnings, including deferred ones;
           * the review state uses only fresh features.
           */

          over += a.retained_score > 60;
          rv_step(s, t, a.count, raw, a.warned);
          priority = rv_priority(s, a.count, raw);
          if (demo && k == 5)
            {
              if (t == 4)
                {
                  ok = ok && s->active && !s->review_peak;
                }
              else if (t == 6)
                {
                  ok = ok && raw > 60 && s->review_peak == 7;
                }
              else if (t == 7)
                {
                  ok = ok && s->first == 3 && s->pending;
                }
            }

          printf("REVIEW STEP group=%s t=%u n=%u bytes=%llu raw_score=%d "
                 "effective_score=%d feat_mask=%d first_over_scan=%u "
                 "shown=%d kernel_pending=%d raw_first=%u "
                 "support_first=%u state=%s active=%u pending=%u "
                 "priority=%s review_peak=%u\n",
                 g->name, t, a.count, a.bytes, raw, a.retained_score,
                 features, a.first_over_seq, a.warned, a.pending,
                 s->first, s->support, s->status, s->active, s->pending,
                 priority, s->review_peak);
        }

      ok = ok && warnings == over && rv_complete(dropped, sampled);
    }

  if (!rv_sync_output())
    {
      ok = 0;
    }

  if (mm_kfence_leak_stop() < 0)
    {
      ok = 0;
    }

  blind2_free_all();
  if (!demo)
    {
      g_blind2_staged_n = 0;
      g_blind2_staged_scans = 0;
    }

  ok = ok && rv_weights() && reports == mm_kfence_report_seq() &&
       (!demo || rv_demo_ok());
  if (ok)
    {
      unsigned int raw = 0;
      unsigned int high = 0;
      unsigned int pending = 0;

      for (k = 0; k < n; k++)
        {
          FAR struct rv_state_s *s = &g_rv[k];

          raw += s->first != 0;
          high += s->active;
          pending += s->pending;
          printf("REVIEW RESULT group=%s raw_first=%u support_first=%u "
                 "shown=%u active=%u state=%s life=unknown "
                 "pending=%u priority=%s\n",
                 groups[k].name, s->first, s->support, s->emitted,
                 s->active, s->status, s->pending,
                 s->active ? "high" : s->pending ? "pending" : "low");
        }

      printf("REVIEW TOTAL first_ever=%u high=%u pending=%u low=%u "
             "review_total=%u\n", raw, high, pending,
             (unsigned int)n - high - pending, high + pending);
    }

  printf("REVIEW DONE groups=%d scans=%u accounting=%s verdict=%s\n",
         n, scans, ok ? "PASS" : "UNKNOWN", ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Explicit scan deadlines for one real application-owned object. An
 * unobserved or interrupted contract cannot be inferred from live count.
 * The driver supplies independent scenario receipts, not real IPC.
 */

static int rv_live(FAR const struct rv_lease_s *l)
{
  FAR void *p = (FAR void *)l->addr;
  FAR struct scope_entry_s *e = scope_find_out(p);

  return e != NULL && e->seq == l->seq && mm_kfence_is_tracked(p);
}

static int rv_receipt(FAR struct rv_lease_s *l,
                      FAR const struct rv_lease_s *from,
                      unsigned int now, unsigned int next_owner,
                      unsigned int due, int acknowledged)
{
  if (!l->valid || !l->due || now >= l->due || l->first_due ||
      !next_owner || l->addr != from->addr || l->seq != from->seq ||
      l->owner != from->owner || l->revision != from->revision ||
      !rv_live(l) || due <= now ||
      (next_owner == l->owner && due <= l->due))
    {
      return 0;
    }

  if (!acknowledged)
    {
      l->valid = 0;
      return 0;
    }

  l->revision++;
  l->owner = next_owner;
  l->due = due;
  return 1;
}

static FAR const char *rv_check(FAR struct rv_lease_s *l, unsigned int now,
                                int complete)
{
  if (!complete || !l->valid || !l->due || !rv_live(l))
    {
      return "unknown";
    }

  if (now < l->due)
    {
      return "within_term";
    }

  if (l->first_due == 0)
    {
      l->first_due = now;
    }

  return "overdue";
}

/* Apply several mutually exclusive contracts to the very same observed
 * two-object trajectory. The second object has no declared deadline.
 * No statement about ownership is inferred for the historical cases.
 */

static int rv_life(void)
{
  static FAR const char * const names[] =
    {
      "undeclared", "held", "accepted", "renewed", "lost_ack",
      "stale_seq", "new_owner_due", "late", "gap"
    };

  static FAR const char * const expect[] =
    {
      "unknown", "overdue", "within_term", "within_term", "unknown",
      "overdue", "overdue", "overdue", "unknown"
    };

  static struct rv_lease_s leases[9];
  struct rv_lease_s old;
  struct rv_lease_s wrong;
  struct scope_result_s cleanup;
  FAR struct scope_entry_s *entry;
  struct mm_kfence_leak_observation_s a;
  unsigned int reports = mm_kfence_report_seq();
  unsigned int epoch = 0;
  FAR void *p[2] =
  {
    NULL, NULL
  };

  unsigned int t;
  int i;
  int ok = 1;

  if (!rv_weights() || scope_begin() != 0)
    {
      return 1;
    }

  if (mm_kfence_leak_try_start((int)getpid()) < 0)
    {
      scope_end(&cleanup);
      return 1;
    }

  for (i = 0; i < 2; i++)
    {
      p[i] = scope_alloc(168);
    }

  entry = scope_find_out(p[0]);
  if (!p[0] || !entry || !p[1] || !entry->seq ||
      g_scope.untracked)
    {
      ok = 0;
      goto done;
    }

  memset(&old, 0, sizeof(old));
  old.addr = (uintptr_t)p[0];
  old.seq = entry->seq;
  old.owner = 1;
  old.revision = 1;
  old.due = 3;
  old.valid = 1;
  wrong = old;
  wrong.seq--;
  for (i = 0; i < 9; i++)
    {
      leases[i] = old;
    }

  leases[0].due = 0;
  for (t = 1; ok && t <= 5; t++)
    {
      if (t == 2 && usleep(2200000) != 0)
        {
          ok = 0;
          break;
        }

      if (t == 2)
        {
          ok = rv_receipt(&leases[2], &old, 2, 2, 7, 1) &&
               !rv_receipt(&leases[2], &old, 2, 1, 8, 1) &&
               rv_receipt(&leases[3], &old, 2, 1, 7, 1) &&
               !rv_receipt(&leases[3], &old, 2, 1, 9, 1) &&
               !rv_receipt(&leases[4], &old, 2, 2, 7, 0) &&
               !rv_receipt(&leases[5], &wrong, 2, 1, 8, 1) &&
               rv_receipt(&leases[6], &old, 2, 2, 4, 1);
        }

      if (t == 4)
        {
          ok = !rv_receipt(&leases[7], &old, 4, 1, 8, 1);
        }

      if (!ok || !rv_sync_output() || mm_kfence_leak_scan() != 0 ||
          !rv_complete(g_scope.dropped0, g_scope.sampled0))
        {
          ok = 0;
          break;
        }

      if (!rt_lookup(p, 2, 168, t, &epoch, &a) || a.retained_score > 60)
        {
          ok = 0;
          break;
        }

      printf("REVIEW CONSTANT t=%u n=%u score=%d raw_first=0\n",
             t, a.count, a.retained_score);
      for (i = 0; i < 9; i++)
        {
          FAR const char *state = rv_check(&leases[i], t, i != 8);

          if (t == 5)
            {
              int pass = strcmp(state, expect[i]) == 0 &&
                         leases[i].first_due ==
                         (strcmp(expect[i], "overdue") == 0 ?
                          leases[i].due : 0);

              ok = ok && pass;
              printf("REVIEW LIFE case=%s owner=%u due=%u first_due=%u "
                     "state=%s verdict=%s\n", names[i], leases[i].owner,
                     leases[i].due, leases[i].first_due, state,
                     pass ? "PASS" : "FAIL");
            }
        }
    }

done:
  if (!rv_sync_output())
    {
      ok = 0;
    }

  if (mm_kfence_leak_stop() < 0)
    {
      ok = 0;
    }

  for (i = 0; i < 2; i++)
    {
      if (p[i] && scope_free(p[i]) < 0)
        {
          ok = 0;
        }
    }

  scope_end(&cleanup);
  ok = ok && rv_weights() && cleanup.verdict == SCOPE_V_CLEAN &&
       reports == mm_kfence_report_seq();
  printf("REVIEW LIFE DONE cases=9 simulated_receipts=1 cleanup=%d "
         "verdict=%s\n", cleanup.leftover, ok ? "PASS" : "FAIL");
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int rv_command(int argc, FAR char *argv[])
{
  if (argc != 3 || mm_kfence_leak_is_active() || g_scope.active)
    {
      puts("REVIEW REJECT need one mode and an idle scanner");
      return 1;
    }

  if (strcmp(argv[2], "life") == 0)
    {
      return rv_life();
    }

  if (strcmp(argv[2], "long") == 0)
    {
      return rv_run(1);
    }

  if (strcmp(argv[2], "run") == 0)
    {
      return rv_run(0);
    }

  puts("REVIEW REJECT use kfence review run|long|life");
  return 1;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int kfence_review_command(int argc, FAR char *argv[])
{
  int sample;

  /* Reject incompatible sessions before changing the staged workload,
   * log mode or sampling override. Editing a pending list is read-only
   * with respect to the scanner.
   */

  if (argc >= 3 && strcmp(argv[1], "blind2") == 0 &&
      (strcmp(argv[2], "clear") == 0 || strcmp(argv[2], "add") == 0))
    {
      return kfence_blind2(argc, argv);
    }

  if (argc >= 2 &&
      (strcmp(argv[1], "leak-attr") == 0 ||
       strcmp(argv[1], "leak-blind") == 0 ||
       strcmp(argv[1], "scope") == 0 ||
       strcmp(argv[1], "leak-follow") == 0 ||
       strcmp(argv[1], "blind2") == 0 ||
       strcmp(argv[1], "enhanced") == 0 ||
       strcmp(argv[1], "enhanced-demo") == 0 ||
       strcmp(argv[1], "review") == 0))
    {
      if (mm_kfence_leak_is_active() || g_scope.active)
        {
          puts("KFENCE BUSY active session preserved");
          return EXIT_FAILURE;
        }

      mm_kfence_perf_stats(NULL, NULL, NULL, &sample, NULL);
      if (sample != 1 || !rv_weights())
        {
          puts("KFENCE REJECT use full sampling and default scores");
          return EXIT_FAILURE;
        }
    }

  if (argc == 2 && strcmp(argv[1], "leak-attr") == 0)
    {
      return kfence_leak_attr();
    }

  if (argc == 2 && strcmp(argv[1], "leak-blind") == 0)
    {
      return kfence_leak_blind();
    }

  if (argc == 2 && strcmp(argv[1], "scope") == 0)
    {
      return kfence_scope();
    }

  if (argc == 2 && strcmp(argv[1], "leak-follow") == 0)
    {
      return kfence_leak_follow();
    }

  if (argc >= 2 && strcmp(argv[1], "blind2") == 0)
    {
      return kfence_blind2(argc, argv);
    }

  if (argc >= 2 && strcmp(argv[1], "enhanced") == 0)
    {
      return rt_run(argc, argv, false);
    }

  if (argc >= 2 && strcmp(argv[1], "enhanced-demo") == 0)
    {
      return rt_run(argc, argv, true);
    }

  if (argc >= 2 && strcmp(argv[1], "review") == 0)
    {
      return rv_command(argc, argv);
    }

  return -ENOENT;
}

#endif /* CONFIG_MM_KFENCE_LEAK */
