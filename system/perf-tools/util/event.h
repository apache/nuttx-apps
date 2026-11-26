/****************************************************************************
 * apps/system/perf-tools/util/event.h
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

#ifndef __APPS_SYSTEM_PERF_TOOLS_UTIL_EVENT_H
#define __APPS_SYSTEM_PERF_TOOLS_UTIL_EVENT_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/perf.h>

#include "evlist.h"

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int check_event(FAR char *evstr, FAR int *evnum);
void print_hwcache_events(void);
void print_hw_events(void);
void print_sw_events(void);
void event_get_name(uint32_t type, uint64_t config,
                    FAR void *buf, size_t size);
int event_set_raw_attrs(FAR char *evstr,
                        FAR struct perf_event_attr_s *attrs);
int event_set_hw_cache_attrs(FAR char *evstr,
                             FAR struct perf_event_attr_s *attrs);
int event_set_hw_attrs(FAR char *evstr,
                       FAR struct perf_event_attr_s *attrs);
int event_set_sw_attrs(FAR char *evstr,
                       FAR struct perf_event_attr_s *attrs);
#endif /* __APPS_SYSTEM_PERF_TOOLS_UTIL_EVENT_H */
