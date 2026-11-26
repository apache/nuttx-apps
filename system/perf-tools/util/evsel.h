/****************************************************************************
 * apps/system/perf-tools/util/evsel.h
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

#ifndef __APPS_SYSTEM_PERF_TOOLS_UTIL_EVSEL_H
#define __APPS_SYSTEM_PERF_TOOLS_UTIL_EVSEL_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/list.h>
#include <nuttx/perf.h>

/****************************************************************************
 * Public Definitions
 ****************************************************************************/

/* Forward declaration breaks the evsel.h <-> evlist.h include cycle.
 * evsel only references struct evlist_s through pointers, so the full
 * definition (in evlist.h) is not needed here.
 */

struct evlist_s;

struct perf_evsel_s
{
  struct list_node node;
  struct perf_event_attr_s attr;
  int evfd;
  int cpu;
  int pid;
  uint64_t count;
  FAR uint64_t *id;
  uint32_t ids;
  uint32_t id_offset;
  int fd_array[CONFIG_SMP_NCPUS];
};

struct evsel_s
{
  struct perf_evsel_s core;
  FAR struct evlist_s *evlist;
  FAR char *name;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

FAR const char *evsel_name(FAR struct evsel_s *evsel);
FAR struct evsel_s *evsel_new(FAR struct perf_event_attr_s *attr);
void evsel_delete(FAR struct evsel_s *evsel);
int evsel_read_counter(FAR struct evsel_s *evsel,
                       FAR struct evlist_s *evlist);
int evsel_open(FAR struct evsel_s *evsel, FAR struct evlist_s *evlist);
int evsel_close(FAR struct evsel_s *evsel, FAR struct evlist_s *evlist);
int evsel_reset(FAR struct evsel_s *evsel, FAR struct evlist_s *evlist);
int evsel_enable(FAR struct evsel_s *evsel, FAR struct evlist_s *evlist);
int evsel_disable(FAR struct evsel_s *evsel, FAR struct evlist_s *evlist);
int evsel_count_start(FAR struct evsel_s *evsel,
                      FAR struct evlist_s *evlist);
int evsel_count_end(FAR struct evsel_s *evsel, FAR struct evlist_s *evlist);

#endif /* __APPS_SYSTEM_PERF_TOOLS_UTIL_EVSEL_H */
