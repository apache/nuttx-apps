/****************************************************************************
 * apps/examples/noteprintf/noteprintf_main.c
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

#include <stdio.h>
#include <syslog.h>
#include <unistd.h>

#include "nuttx/sched_note.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define MAIN_MODULE NOTE_MODULE('m', 'a', 'i', 'n')

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * noteprintf_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  char *str      = "sched note test";
  int count      = 0;
  char c         = 1;
  short s        = 2;
  int i          = 3;
  long l         = 4;
  long long ll   = 5;
  intmax_t im    = 6;
  size_t sz      = 7;
  ptrdiff_t ptr  = 8;
#ifdef CONFIG_HAVE_FLOAT
  float f        = 0.1;
#endif
#ifdef CONFIG_HAVE_DOUBLE
  double d       = 0.2;
#endif
#ifdef CONFIG_HAVE_LONG_DOUBLE
  long double ld = 0.3;
#endif

  while (1)
    {
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO,
                        "sched note test count = %d.", count++);
      sched_note_mark(NOTE_TAG_ALWAYS, str);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%hhd", c);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%hd", s);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%d", i);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%ld", l);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%lld", ll);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%jd", im);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%zd", sz);
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%td", ptr);
#ifdef CONFIG_HAVE_FLOAT
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%e", f);
#endif
#ifdef CONFIG_HAVE_DOUBLE
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%le", d);
#endif
#ifdef CONFIG_HAVE_LONG_DOUBLE
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO, "%Le", ld);
#endif
      sched_note_printf(NOTE_TAG_ALWAYS, LOG_INFO,
                        "%hhd  %hd  %d  %ld  %lld  %jd  %zd  %td",
                        c,    s,   i,  l,    ll,  im,  sz,  ptr);
      usleep(10);
    }

  return 0;
}
