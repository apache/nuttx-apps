/****************************************************************************
 * apps/system/perf-tools/util/evlist.c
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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <nuttx/list.h>

#include "event.h"
#include "evlist.h"
#include "evsel.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void perf_evlist_init(FAR struct perf_evlist_s *evlist)
{
  list_initialize(&evlist->entries);
  evlist->nr_entries = 0;
}

static void perf_evlist_add(FAR struct perf_evlist_s *evlist,
                            FAR struct perf_evsel_s *evsel)
{
  list_add_tail(&evlist->entries, &evsel->node);
  evlist->nr_entries += 1;
}

static int evlist_add_attrs(FAR struct evlist_s *evlist,
                            FAR struct perf_event_attr_s *attrs,
                            size_t nr_attrs, int cpu)
{
  FAR struct evsel_s *evsel;
  FAR struct perf_evsel_s *psel;
  FAR struct perf_evsel_s *tmp;
  size_t i;

  for (i = 0; i < nr_attrs; i++)
    {
      evsel = evsel_new(attrs + i);
      if (evsel == NULL)
        {
          goto out_delete;
        }

      evsel->core.cpu = cpu;
      evsel->core.pid = evlist->pid;
      evlist_add(evlist, evsel);
    }

  return 0;

out_delete:
  list_for_every_entry_safe(&evlist->core.entries, psel, tmp,
                            struct perf_evsel_s, node)
    {
      list_delete(&psel->node);
      evsel_delete(list_container_of(psel, struct evsel_s, core));
    }

  evlist->core.nr_entries = 0;

  return -ENOMEM;
}

static void evlist_init(FAR struct evlist_s *evlist)
{
  perf_evlist_init(&evlist->core);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

FAR struct evlist_s *evlist_new(void)
{
  FAR struct evlist_s *evlist = zalloc(sizeof(struct evlist_s));

  if (evlist != NULL)
    {
      evlist_init(evlist);
    }

  return evlist;
}

int evlist_delete(FAR struct evlist_s *evlist)
{
  FAR struct perf_evsel_s *psel;
  FAR struct perf_evsel_s *tmp;

  if (evlist == NULL)
    {
      return -EINVAL;
    }

  list_for_every_entry_safe(&evlist->core.entries, psel, tmp,
                            struct perf_evsel_s, node)
    {
      evsel_delete(list_container_of(psel, struct evsel_s, core));
    }

  evlist->core.nr_entries = 0;

  free(evlist->attrs);
  free(evlist);

  return 0;
}

void evlist_add(FAR struct evlist_s *evlist, FAR struct evsel_s *entry)
{
  perf_evlist_add(&evlist->core, &entry->core);
  entry->evlist = evlist;
}

int evlist_set_attrs(FAR struct evlist_s *evlist,
                     uint32_t type, FAR const uint64_t *config, size_t nr)
{
  int i;
  int status = 0;

  evlist->attrs = zalloc(nr * sizeof(struct perf_event_attr_s));
  if (!evlist->attrs)
    {
      printf("Zalloc attrs failed!\n");
      return -ENOMEM;
    }

  for (i = 0; i < nr; i++)
    {
      evlist->attrs[i].type = type;
      evlist->attrs[i].config = config[i];
      evlist->attrs[i].size = sizeof(struct perf_event_attr_s);
      evlist->attrs[i].disabled = 1;
      evlist->attrs[i].inherit = 1;
      evlist->attrs[i].enable_on_exec = evlist->enable_on_exec;
    }

  if (evlist->system_wide)
    {
      for (i = 0; i < CONFIG_SMP_NCPUS; i++)
        {
          status = evlist_add_attrs(evlist, evlist->attrs, nr, i);
        }
    }
  else
    {
      status = evlist_add_attrs(evlist, evlist->attrs, nr, evlist->cpu);
    }

  return status;
}

int evlist_set_attrs_by_str(FAR struct evlist_s *evlist, FAR char *evstr)
{
  int i;
  int status;
  int evnum = 0;

  if (!evstr)
    {
      return -EINVAL;
    }

  status = check_event(evstr, &evnum);
  if (status < 0)
    {
      return -EINVAL;
    }

  evlist->attrs = zalloc(evnum * sizeof(struct perf_event_attr_s));
  if (!evlist->attrs)
    {
      printf("Zalloc attrs failed!\n");
      return -ENOMEM;
    }

  if (status == PERF_TYPE_HARDWARE)
    {
      event_set_hw_attrs(evstr, evlist->attrs);
    }
  else if (status == PERF_TYPE_SOFTWARE)
    {
      event_set_sw_attrs(evstr, evlist->attrs);
    }
  else if (status == PERF_TYPE_HW_CACHE)
    {
      event_set_hw_cache_attrs(evstr, evlist->attrs);
    }
  else if (status == PERF_TYPE_RAW)
    {
      event_set_raw_attrs(evstr, evlist->attrs);
    }

  for (i = 0; i < evnum; i++)
    {
      evlist->attrs[i].enable_on_exec = evlist->enable_on_exec;
    }

  if (evlist->system_wide)
    {
      for (i = 0; i < CONFIG_SMP_NCPUS; i++)
        {
          status = evlist_add_attrs(evlist, evlist->attrs, evnum, i);
        }
    }
  else
    {
      status = evlist_add_attrs(evlist, evlist->attrs, evnum, evlist->cpu);
    }

  return status;
}

int evlist_print_counters(FAR struct evlist_s *evlist)
{
  FAR struct perf_evsel_s *psel;
  FAR struct evsel_s *evsel;
  FAR struct list_node *node;
#if CONFIG_SMP_NCPUS > 1
  struct evlist_count_s *evcnt;
  int i = 0;

  if (evlist->system_wide)
    {
      int num = evlist->core.nr_entries / CONFIG_SMP_NCPUS;

      evcnt = zalloc(num * sizeof(struct evlist_count_s));
      if (!evcnt)
        {
          return -ENOMEM;
        }

      list_for_every(&(evlist->core.entries), node)
        {
          psel = list_container_of(node, struct perf_evsel_s, node);
          evsel = list_container_of(psel, struct evsel_s, core);
          evcnt[i % num].count += evsel->core.count;
          if (i < num)
            {
              evcnt[i].name = evsel_name(evsel);
            }

          i++;
        }

      for (i = 0; i < num; i++)
        {
          printf("%10lld\t %s\n", (long long)evcnt[i].count, evcnt[i].name);
        }

      free(evcnt);
    }
  else
#endif
    {
      list_for_every(&(evlist->core.entries), node)
        {
          psel = list_container_of(node, struct perf_evsel_s, node);
          evsel = list_container_of(psel, struct evsel_s, core);

          /* There is no need to print events indicating that
           * a hardware PMU count cannot be matched.
           */

          if (evsel->core.evfd < 0)
            {
              continue;
            }

          printf("%10" PRIu64 "\t %s\n", evsel->core.count,
                 evsel_name(evsel));
        }
    }

  return 0;
}
