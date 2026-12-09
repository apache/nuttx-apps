/****************************************************************************
 * apps/testing/ostest/accept_cancel.c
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

#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>

#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

#include <assert.h>

#if defined(CONFIG_NET_LOCAL) && defined(CONFIG_NET_LOCAL_STREAM) && \
    !defined(CONFIG_SMP)

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ACCEPT_CANCEL_PATH "/tmp/accept-cancel.sock"
#define ACCEPT_CANCEL_FDS  64

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int g_listener;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: accept_cancel_count_fds
 ****************************************************************************/

static int accept_cancel_count_fds(void)
{
  int count = 0;
  int fd;

  for (fd = 3; fd < ACCEPT_CANCEL_FDS; fd++)
    {
      if (fcntl(fd, F_GETFD) >= 0)
        {
          count++;
        }
    }

  return count;
}

/****************************************************************************
 * Name: accept_cancel_worker
 ****************************************************************************/

static void *accept_cancel_worker(void *parameter)
{
  struct sockaddr_un addr;
  socklen_t addrlen = sizeof(addr);
  int fd;

  (void)parameter;

  fd = accept(g_listener, (struct sockaddr *)&addr, &addrlen);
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
 * Name: accept_cancel_test
 ****************************************************************************/

void accept_cancel_test(void)
{
  struct sockaddr_un addr;
  pthread_attr_t attr;
  struct sched_param param;
  pthread_t waiter;
  pthread_addr_t result;
  int listener;
  int client;
  int before;
  int after;
  int status;

  printf("accept_cancel_test: start\n");

  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_LOCAL;
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", ACCEPT_CANCEL_PATH);

  unlink(ACCEPT_CANCEL_PATH);
  listener = socket(AF_LOCAL, SOCK_STREAM, 0);
  if (listener < 0)
    {
      printf("accept_cancel_test: Skipped (socket failed, errno=%d)\n",
             errno);
      return;
    }

  status = bind(listener, (struct sockaddr *)&addr, sizeof(addr));
  if (status != 0)
    {
      printf("accept_cancel_test: Skipped (bind failed, errno=%d)\n", errno);
      close(listener);
      return;
    }

  status = listen(listener, 1);
  if (status != 0)
    {
      printf("accept_cancel_test: Skipped (listen failed, errno=%d)\n",
             errno);
      close(listener);
      unlink(ACCEPT_CANCEL_PATH);
      return;
    }

  g_listener = listener;
  before = accept_cancel_count_fds();

  status = pthread_attr_init(&attr);
  if (status != 0)
    {
      printf("accept_cancel_test: ERROR pthread_attr_init failed, %d\n",
             status);
      ASSERT(false);
      return;
    }

  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  pthread_attr_getschedparam(&attr, &param);
  param.sched_priority = sched_get_priority_min(SCHED_FIFO);
  pthread_attr_setschedparam(&attr, &param);

  status = pthread_create(&waiter, &attr, accept_cancel_worker, NULL);
  if (status != 0)
    {
      printf("accept_cancel_test: ERROR pthread_create failed, %d\n",
             status);
      ASSERT(false);
      return;
    }

  usleep(100 * 1000);

  client = socket(AF_LOCAL, SOCK_STREAM, 0);
  if (client < 0)
    {
      printf("accept_cancel_test: ERROR client socket failed, %d\n", errno);
      ASSERT(false);
      return;
    }

  status = connect(client, (struct sockaddr *)&addr, sizeof(addr));
  if (status != 0)
    {
      printf("accept_cancel_test: ERROR connect failed, %d\n", errno);
      ASSERT(false);
      return;
    }

  /* The worker cannot run while this thread has the higher priority.  The
   * connection is queued, so its accept() will complete with a new socket
   * and then see the pending cancellation on the way out.
   */

  status = pthread_cancel(waiter);
  if (status != 0)
    {
      printf("accept_cancel_test: ERROR pthread_cancel failed, %d\n",
             status);
      ASSERT(false);
      return;
    }

  status = pthread_join(waiter, &result);
  if (status != 0)
    {
      printf("accept_cancel_test: ERROR pthread_join failed, %d\n", status);
      ASSERT(false);
      return;
    }

  close(client);
  after = accept_cancel_count_fds();

  if (result != PTHREAD_CANCELED)
    {
      printf("accept_cancel_test: ERROR expected cancel, got %p\n", result);
      ASSERT(false);
    }
  else if (after != before)
    {
      printf("accept_cancel_test: ERROR leaked socket: before=%d after=%d\n",
             before, after);
      ASSERT(false);
    }
  else
    {
      printf("accept_cancel_test: PASS no socket leaked\n");
    }

  pthread_attr_destroy(&attr);
  close(listener);
  unlink(ACCEPT_CANCEL_PATH);
}

#else

void accept_cancel_test(void)
{
  printf("accept_cancel_test: Skipped\n");
}

#endif
