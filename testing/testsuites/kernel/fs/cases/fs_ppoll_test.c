/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_ppoll_test.c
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
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <cmocka.h>
#include "fstest.h"

#if defined(CONFIG_PIPES) && CONFIG_DEV_PIPE_SIZE > 0

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* 4294968 seconds are 4294968000 milliseconds, more than INT_MAX.  Cut to
 * 32 bits, the value is 704 milliseconds.
 */

#define PPOLL_LONG_SEC   4294968
#define PPOLL_WRITE_USEC 1500000

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR void *ppoll_writer(FAR void *arg)
{
  FAR int *fd = arg;

  usleep(PPOLL_WRITE_USEC);
  write(*fd, "x", 1);
  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_ppoll01
 *
 * Description:
 *   ppoll() with a timeout of more than INT_MAX milliseconds waits for the
 *   data that a thread writes after 1.5 seconds.
 *
 ****************************************************************************/

void test_nuttx_fs_ppoll01(FAR void **state)
{
  struct timespec timeout;
  struct pollfd fds;
  pthread_t thread;
  int pipefd[2];
  int ret;

  assert_int_equal(pipe2(pipefd, O_CLOEXEC), 0);
  assert_int_equal(pthread_create(&thread, NULL, ppoll_writer,
                                  &pipefd[1]), 0);

  timeout.tv_sec  = PPOLL_LONG_SEC;
  timeout.tv_nsec = 0;
  fds.fd          = pipefd[0];
  fds.events      = POLLIN;
  fds.revents     = 0;

  ret = ppoll(&fds, 1, &timeout, NULL);

  pthread_join(thread, NULL);
  close(pipefd[0]);
  close(pipefd[1]);

  assert_int_equal(ret, 1);
  assert_true((fds.revents & POLLIN) != 0);
}

#endif
