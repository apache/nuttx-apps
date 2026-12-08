/****************************************************************************
 * apps/testing/ostest/open_cancel.c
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

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#if defined(CONFIG_PIPES) && !defined(CONFIG_SMP)

#define OPEN_CANCEL_FIFO "/tmp/open-cancel-fifo"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: open_cancel_count_fds
 *
 * Description:
 *   Count the file descriptors that are open in this task group.
 *
 ****************************************************************************/

static int open_cancel_count_fds(void)
{
  int count = 0;
  int fd;

  for (fd = 3; fd < 64; fd++)
    {
      if (fcntl(fd, F_GETFD) >= 0)
        {
          count++;
        }
    }

  return count;
}

/****************************************************************************
 * Name: open_cancel_worker
 *
 * Description:
 *   Block in open() until the main thread opens the other end of the FIFO.
 *
 ****************************************************************************/

static void *open_cancel_worker(void *parameter)
{
  int fd;

  (void)parameter;
  fd = open(OPEN_CANCEL_FIFO, O_RDONLY);
  if (fd >= 0)
    {
      close(fd);
    }

  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: open_cancel_test
 *
 * Description:
 *   Cancel a thread whose open() has completed but whose cancellation
 *   point has not been left yet.  The file descriptor must not leak.
 *
 ****************************************************************************/

void open_cancel_test(void)
{
  pthread_attr_t attr;
  struct sched_param param;
  pthread_t waiter;
  pthread_addr_t result;
  int before;
  int after;
  int wfd;
  int status;

  printf("open_cancel_test: start\n");

  unlink(OPEN_CANCEL_FIFO);
  status = mkfifo(OPEN_CANCEL_FIFO, 0666);
  if (status != 0)
    {
      printf("open_cancel_test: Skipped (mkfifo failed, status=%d)\n",
             errno);
      return;
    }

  before = open_cancel_count_fds();

  status = pthread_attr_init(&attr);
  if (status != 0)
    {
      printf("open_cancel_test: ERROR pthread_attr_init failed, status=%d\n",
             status);
      ASSERT(false);
      return;
    }

  /* Keep the worker at a lower priority so that the main thread can open
   * the FIFO and cancel the worker before it runs again.
   */

  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  pthread_attr_getschedparam(&attr, &param);
  param.sched_priority = sched_get_priority_min(SCHED_FIFO);
  pthread_attr_setschedparam(&attr, &param);

  status = pthread_create(&waiter, &attr, open_cancel_worker, NULL);
  if (status != 0)
    {
      printf("open_cancel_test: ERROR pthread_create failed, status=%d\n",
             status);
      ASSERT(false);
      return;
    }

  usleep(100 * 1000);

  /* Opening the write end completes the worker's open().  Cancel before
   * the worker can leave the cancellation point.
   */

  wfd = open(OPEN_CANCEL_FIFO, O_WRONLY);
  if (wfd < 0)
    {
      printf("open_cancel_test: ERROR writer open failed, status=%d\n",
             errno);
      ASSERT(false);
      return;
    }

  status = pthread_cancel(waiter);
  if (status != 0)
    {
      printf("open_cancel_test: ERROR pthread_cancel failed, status=%d\n",
             status);
      ASSERT(false);
      return;
    }

  status = pthread_join(waiter, &result);
  if (status != 0)
    {
      printf("open_cancel_test: ERROR pthread_join failed, status=%d\n",
             status);
      ASSERT(false);
      return;
    }

  close(wfd);
  after = open_cancel_count_fds();

  if (result != PTHREAD_CANCELED)
    {
      printf("open_cancel_test: ERROR expected result=%p, got %p\n",
             PTHREAD_CANCELED, result);
      ASSERT(false);
    }
  else if (after != before)
    {
      printf("open_cancel_test: ERROR leaked fd: before=%d after=%d\n",
             before, after);
      ASSERT(false);
    }
  else
    {
      printf("open_cancel_test: PASS no fd leaked\n");
    }

  pthread_attr_destroy(&attr);
  unlink(OPEN_CANCEL_FIFO);
}

#else

void open_cancel_test(void)
{
  printf("open_cancel_test: Skipped\n");
}

#endif
