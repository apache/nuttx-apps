/****************************************************************************
 * apps/system/perf-tools/util/event.c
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

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>

#include <nuttx/perf.h>

#include "event.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PERF_STAT_DEFAULT_MAX_EVSTR   64
#define C(x)                          PERF_COUNT_HW_CACHE_##x
#define CACHE_READ                    (1 << C(OP_READ))
#define CACHE_WRITE                   (1 << C(OP_WRITE))
#define CACHE_PREFETCH                (1 << C(OP_PREFETCH))
#define COP(x)                        (1 << x)

/****************************************************************************
 * Private Data
 ****************************************************************************/

/****************************************************************************
 * cache operation stat
 * L1I : Read and prefetch only
 * ITLB and BPU : Read-only
 ****************************************************************************/

static const unsigned long g_perf_hw_cache_stat[C(MAX)] =
{
  [C(L1D)]  = (CACHE_READ | CACHE_WRITE | CACHE_PREFETCH),
  [C(L1I)]  = (CACHE_READ | CACHE_PREFETCH),
  [C(LL)]   = (CACHE_READ | CACHE_WRITE | CACHE_PREFETCH),
  [C(DTLB)] = (CACHE_READ | CACHE_WRITE | CACHE_PREFETCH),
  [C(ITLB)] = (CACHE_READ),
  [C(BPU)]  = (CACHE_READ),
  [C(NODE)] = (CACHE_READ | CACHE_WRITE | CACHE_PREFETCH),
};

static FAR const char
*g_perf_hw_cache_names[PERF_COUNT_HW_CACHE_MAX] =
{
  [PERF_COUNT_HW_CACHE_L1D]  = "L1-dcache",
  [PERF_COUNT_HW_CACHE_L1I]  = "L1-icache",
  [PERF_COUNT_HW_CACHE_LL]   = "LLC",
  [PERF_COUNT_HW_CACHE_DTLB] = "dTLB",
  [PERF_COUNT_HW_CACHE_ITLB] = "iTLB",
  [PERF_COUNT_HW_CACHE_BPU]  = "branch",
  [PERF_COUNT_HW_CACHE_NODE] = "node",
};

static FAR const char
*g_perf_hw_cache_names_op[PERF_COUNT_HW_CACHE_OP_MAX] =
{
  [PERF_COUNT_HW_CACHE_OP_READ]     = "load",
  [PERF_COUNT_HW_CACHE_OP_WRITE]    = "store",
  [PERF_COUNT_HW_CACHE_OP_PREFETCH] = "prefetch",
};

static FAR const char
*g_perf_hw_cache_names_result[PERF_COUNT_HW_CACHE_RESULT_MAX] =
{
  [PERF_COUNT_HW_CACHE_RESULT_ACCESS] = "refs",
  [PERF_COUNT_HW_CACHE_RESULT_MISS]   = "misses",
};

static FAR const char
*const g_perf_hw_names[PERF_COUNT_HW_MAX] =
{
  "cycles",
  "instructions",
  "cache-references",
  "cache-misses",
  "branches",
  "branch-misses",
  "bus-cycles",
  "stalled-cycles-frontend",
  "stalled-cycles-backend",
  "ref-cycles",
};

static FAR const char *const
g_perf_sw_names[PERF_COUNT_SW_MAX] =
{
  [PERF_COUNT_SW_CPU_CLOCK]        = "cpu-clock",
  [PERF_COUNT_SW_TASK_CLOCK]       = "task-clock",
  [PERF_COUNT_SW_PAGE_FAULTS]      = "page-faults",
  [PERF_COUNT_SW_CONTEXT_SWITCHES] = "context-switches",
  [PERF_COUNT_SW_CPU_MIGRATIONS]   = "cpu-migrations",
  [PERF_COUNT_SW_PAGE_FAULTS_MIN]  = "minor-faults",
  [PERF_COUNT_SW_PAGE_FAULTS_MAJ]  = "major-faults",
  [PERF_COUNT_SW_ALIGNMENT_FAULTS] = "alignment-faults",
  [PERF_COUNT_SW_EMULATION_FAULTS] = "emulation-faults",
  [PERF_COUNT_SW_DUMMY]            = "dummy",
  [PERF_COUNT_SW_BPF_OUTPUT]       = "bpf-output",
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static bool event_is_supported(uint8_t type, uint64_t config)
{
  bool ret = false;
  struct evsel_s *evsel;
  struct perf_event_attr_s attr =
    {
      .type = type,
      .config = config,
      .disabled = 1,
    };

  evsel = evsel_new(&attr);
  if (evsel)
    {
      ret = evsel_open(evsel, NULL) >= 0;
      evsel_delete(evsel);
    }

  return ret;
}

static int parse_aliases(FAR const char *str,
                         FAR const char *const names[],
                         int size, FAR int *longest)
{
  int n;
  int i;

  *longest = -1;
  for (i = 0; i < size; i++)
    {
      n = strlen(names[i]);
      if (n > *longest && !strncasecmp(str, names[i], n))
        {
          *longest = n;
        }

      if (*longest > 0)
        {
          return i;
        }
    }

  return -1;
}

static bool event_is_cache_op_valid(uint8_t type, uint8_t op)
{
  if (g_perf_hw_cache_stat[type] & COP(op))
    {
      return true;
    }
  else
    {
      return false;
    }
}

static int parse_hw_cache_events(FAR const char *name, FAR uint64_t *config)
{
  int len;
  int cache_type = -1;
  int cache_op = -1;
  int cache_result = -1;
  const char *str = name;
  const char *name_end = &name[strlen(name) + 1];

  cache_type = parse_aliases(str, g_perf_hw_cache_names,
                             PERF_COUNT_HW_CACHE_MAX, &len);
  if (cache_type == -1)
    {
      return -EINVAL;
    }

  str += len + 1;
  if (str < name_end)
    {
      cache_op = parse_aliases(str, g_perf_hw_cache_names_op,
                               PERF_COUNT_HW_CACHE_OP_MAX, &len);
      if (cache_op >= 0)
        {
          if (!event_is_cache_op_valid(cache_type, cache_op))
            {
              return -EINVAL;
            }

          str += len + 1;
        }
      else
        {
          return -EINVAL;
        }
    }

  if (str < name_end)
    {
      cache_result = parse_aliases(str, g_perf_hw_cache_names_result,
                                   PERF_COUNT_HW_CACHE_RESULT_MAX, &len);
      if (cache_result < 0)
        {
          return -EINVAL;
        }
    }

  if (cache_op == -1)
    {
      cache_op = PERF_COUNT_HW_CACHE_OP_READ;
    }

  if (cache_result == -1)
    {
      cache_result = PERF_COUNT_HW_CACHE_RESULT_ACCESS;
    }

  if (config)
    {
      *config = cache_type | (cache_op << 8) | (cache_result << 16);
    }

  return 0;
}

static int check_raw_event(FAR char *evstr)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  int evnum = 0;
  int cnum = 0;
  int i;
  int len = strlen(evstr);

  if (len == 1)
    {
      return 0;
    }

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          if (strncmp(evstr + cnum, "r", 1))
            {
              return 0;
            }

          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return 0;
            }

          strncpy(buf, evstr + cnum + 1, i - cnum - 1);
          if (strlen(buf) == 0)
            {
              return 0;
            }

          if (strspn(buf, "0123456789abcdefABCDEF") != strlen(buf))
            {
              return 0;
            }

          cnum = i + 1;
          evnum++;
        }
    }

  return evnum;
}

static int check_hw_cache_event(FAR char *evstr)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  int evnum = 0;
  int cnum = 0;
  int i;
  int len = strlen(evstr);

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return 0;
            }

          strncpy(buf, evstr + cnum, i - cnum);
          if (parse_hw_cache_events(buf, NULL) < 0)
            {
              return 0;
            }

          cnum = i + 1;
          evnum++;
        }
    }

  return evnum;
}

static int check_hw_event(FAR char *evstr)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  int evnum = 0;
  int cnum = 0;
  int i;
  int j;
  int len = strlen(evstr);

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return 0;
            }

          strncpy(buf, evstr + cnum, i - cnum);
          for (j = 0; j < PERF_COUNT_HW_MAX; j++)
            {
              if (!strcmp(g_perf_hw_names[j], buf))
                {
                  break;
                }
            }

          if (j >= PERF_COUNT_HW_MAX)
            {
              return 0;
            }

          cnum = i + 1;
          evnum++;
        }
    }

  return evnum;
}

static int
event_hw_cache_type_op_res_name(uint8_t type, uint8_t op, uint8_t result,
                                FAR char *bf, size_t size)
{
  if (result)
    {
      return snprintf(bf, size, "%s-%s-%s", g_perf_hw_cache_names[type],
                       g_perf_hw_cache_names_op[op],
                       g_perf_hw_cache_names_result[result]);
    }

  return snprintf(bf, size, "%s-%s", g_perf_hw_cache_names[type],
                       g_perf_hw_cache_names_op[op]);
}

static int event_hw_cache_name(uint64_t config, FAR char *buf,
                               size_t size)
{
  uint8_t op;
  uint8_t result;
  uint8_t type = (config >>  0) & 0xff;
  const char *err = "unknown-ext-hardware-cache-type";

  if (type >= PERF_COUNT_HW_CACHE_MAX)
    {
      goto out_err;
    }

  op = (config >>  8) & 0xff;
  err = "unknown-ext-hardware-cache-op";
  if (op >= PERF_COUNT_HW_CACHE_OP_MAX)
    {
      goto out_err;
    }

  result = (config >> 16) & 0xff;
  err = "unknown-ext-hardware-cache-result";
  if (result >= PERF_COUNT_HW_CACHE_RESULT_MAX)
    {
      goto out_err;
    }

  err = "invalid-cache";
  if (!event_is_cache_op_valid(type, op))
    {
      goto out_err;
    }

  return event_hw_cache_type_op_res_name(type, op, result, buf, size);

out_err:
  return snprintf(buf, size, "%s", err);
}

static int event_raw_name(uint64_t config, FAR char *buf,
                          size_t size)
{
  return snprintf(buf, size, "r%" PRIx64, config);
}

static int event_hw_name(uint64_t config, FAR char *buf,
                         size_t size)
{
  if (config < PERF_COUNT_HW_MAX && g_perf_hw_names[config])
    {
      return snprintf(buf, size, "%s", g_perf_hw_names[config]);
    }
  else
    {
      return snprintf(buf, size, "%s", "unknown-hardware");
    }
}

static int event_sw_name(uint64_t config, FAR char *buf,
                         size_t size)
{
  if (config < PERF_COUNT_SW_MAX && g_perf_sw_names[config])
    {
      return snprintf(buf, size, "%s", g_perf_sw_names[config]);
    }
  else
    {
      return snprintf(buf, size, "%s", "unknown-software");
    }
}

static int check_sw_event(FAR char *evstr)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  int evnum = 0;
  int cnum = 0;
  int i;
  int j;
  int len = strlen(evstr);

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return 0;
            }

          strncpy(buf, evstr + cnum, i - cnum);

          /* perf software aliases */

          if (!strcmp(buf, "cs"))
            {
              strlcpy(buf, "context-switches", sizeof(buf));
            }
          else if (!strcmp(buf, "migrations"))
            {
              strlcpy(buf, "cpu-migrations", sizeof(buf));
            }
          else if (!strcmp(buf, "faults"))
            {
              strlcpy(buf, "page-faults", sizeof(buf));
            }

          for (j = 0; j < PERF_COUNT_SW_MAX; j++)
            {
              if (g_perf_sw_names[j] && !strcmp(g_perf_sw_names[j], buf))
                {
                  break;
                }
            }

          if (j >= PERF_COUNT_SW_MAX)
            {
              return 0;
            }

          cnum = i + 1;
          evnum++;
        }
    }

  return evnum;
}

int event_set_sw_attrs(FAR char *evstr,
                       FAR struct perf_event_attr_s *attrs)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  int evnum = 0;
  int cnum = 0;
  int i;
  int j;
  int len = strlen(evstr);

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return -EINVAL;
            }

          strncpy(buf, evstr + cnum, i - cnum);

          /* perf software aliases */

          if (!strcmp(buf, "cs"))
            {
              strlcpy(buf, "context-switches", sizeof(buf));
            }
          else if (!strcmp(buf, "migrations"))
            {
              strlcpy(buf, "cpu-migrations", sizeof(buf));
            }
          else if (!strcmp(buf, "faults"))
            {
              strlcpy(buf, "page-faults", sizeof(buf));
            }

          for (j = 0; j < PERF_COUNT_SW_MAX; j++)
            {
              if (g_perf_sw_names[j] && !strcmp(g_perf_sw_names[j], buf))
                {
                  attrs[evnum].type = PERF_TYPE_SOFTWARE;
                  attrs[evnum].config = j;
                  attrs[evnum].size = sizeof(struct perf_event_attr_s);
                  attrs[evnum].disabled = 1;
                  attrs[evnum].inherit = 1;
                  break;
                }
            }

          cnum = i + 1;
          evnum++;
        }
    }

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void print_hwcache_events(void)
{
  int type;
  int op;
  int res;
  int ret;
  uint64_t config;

  for (type = 0; type < PERF_COUNT_HW_CACHE_MAX; type++)
    {
      for (op = 0; op < PERF_COUNT_HW_CACHE_OP_MAX; op++)
        {
          if (!event_is_cache_op_valid(type, op))
            {
              continue;
            }

          for (res = 0; res < PERF_COUNT_HW_CACHE_RESULT_MAX; res++)
            {
              char name[64];

              event_hw_cache_type_op_res_name(type, op, res,
                                              name, sizeof(name));
              ret = parse_hw_cache_events(name, &config);
              if (ret || !event_is_supported(PERF_TYPE_HW_CACHE, config))
                {
                  continue;
                }

              printf("  %-32s\t [Hardware cache event]\n", name);
            }
        }
    }

  printf("\n");
}

void print_hw_events(void)
{
  int i;

  for (i = 0; i < PERF_COUNT_HW_MAX; i++)
    {
      if (!event_is_supported(PERF_TYPE_HARDWARE, i))
        {
          continue;
        }

      printf("  %-32s\t [Hardware event]\n", g_perf_hw_names[i]);
    }

  printf("\n");
}

void print_sw_events(void)
{
  int i;

  for (i = 0; i < PERF_COUNT_SW_MAX; i++)
    {
      if (g_perf_sw_names[i] == NULL)
        {
          continue;
        }

      printf("  %-32s\t [Software event]\n", g_perf_sw_names[i]);
    }

  printf("\n");
}

void event_get_name(uint32_t type, uint64_t config,
                    FAR void *buf, size_t size)
{
  switch (type)
    {
      case PERF_TYPE_HARDWARE:
        event_hw_name(config, buf, size);
        break;
      case PERF_TYPE_SOFTWARE:
        event_sw_name(config, buf, size);
        break;
      case PERF_TYPE_HW_CACHE:
        event_hw_cache_name(config, buf, size);
        break;
      case PERF_TYPE_RAW:
        event_raw_name(config, buf, size);
        break;
      default:
        snprintf(buf, size, "unknown attr type: %" PRIu32, type);
        break;
    }
}

int event_set_raw_attrs(FAR char *evstr,
                        FAR struct perf_event_attr_s *attrs)
{
  char *ptr = evstr;
  int evnum = 0;

  for (ptr++; ; ptr += 2)
    {
      attrs[evnum].type = PERF_TYPE_RAW;
      attrs[evnum].config = strtol(ptr, &ptr, 16);
      attrs[evnum].size = sizeof(struct perf_event_attr_s);
      attrs[evnum].disabled = 1;
      attrs[evnum].inherit = 1;
      if (*ptr == '\0')
        {
          break;
        }

      evnum++;
    }

  return 0;
}

int event_set_hw_cache_attrs(FAR char *evstr,
                             FAR struct perf_event_attr_s *attrs)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  uint64_t config;
  int evnum = 0;
  int cnum = 0;
  int i;
  int len = strlen(evstr);

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return -EINVAL;
            }

          strncpy(buf, evstr + cnum, i - cnum);
          parse_hw_cache_events(buf, &config);
          attrs[evnum].type = PERF_TYPE_HW_CACHE;
          attrs[evnum].config = config;
          attrs[evnum].size = sizeof(struct perf_event_attr_s);
          attrs[evnum].disabled = 1;
          attrs[evnum].inherit = 1;
          cnum = i + 1;
          evnum++;
        }
    }

  return 0;
}

int event_set_hw_attrs(FAR char *evstr,
                       FAR struct perf_event_attr_s *attrs)
{
  char buf[PERF_STAT_DEFAULT_MAX_EVSTR];
  int evnum = 0;
  int cnum = 0;
  int i;
  int j;
  int len = strlen(evstr);

  for (i = 0; i <= len; i++)
    {
      if (evstr[i] == ',' || evstr[i] == '\0')
        {
          memset(buf, 0, sizeof(buf));
          if (i - cnum > sizeof(buf))
            {
              printf("The event name is too long, %d\n", i - cnum);
              return -EINVAL;
            }

          strncpy(buf, evstr + cnum, i - cnum);
          for (j = 0; j < PERF_COUNT_HW_MAX; j++)
            {
              if (!strcmp(g_perf_hw_names[j], buf))
                {
                  attrs[evnum].type = PERF_TYPE_HARDWARE;
                  attrs[evnum].config = j;
                  attrs[evnum].size = sizeof(struct perf_event_attr_s);
                  attrs[evnum].disabled = 1;
                  attrs[evnum].inherit = 1;
                  break;
                }
            }

          cnum = i + 1;
          evnum++;
        }
    }

  return 0;
}

int check_event(FAR char *evstr, FAR int *evnum)
{
  *evnum = check_hw_event(evstr);
  if (*evnum)
    {
      return PERF_TYPE_HARDWARE;
    }

  *evnum = check_sw_event(evstr);
  if (*evnum)
    {
      return PERF_TYPE_SOFTWARE;
    }

  *evnum = check_hw_cache_event(evstr);
  if (*evnum)
    {
      return PERF_TYPE_HW_CACHE;
    }

  *evnum = check_raw_event(evstr);
  if (*evnum)
    {
      return PERF_TYPE_RAW;
    }

  printf("Event syntax error: %s\n", evstr);
  return -EINVAL;
}
