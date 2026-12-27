/****************************************************************************
 * apps/testing/ostest/task_heap.c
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

#include <sys/param.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <sched.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The stack of the task is in its heap.  The simulator makes it larger. */

#ifdef CONFIG_SIM_STACKSIZE_ADJUSTMENT
#  define TASK_HEAPSIZE (16384 + CONFIG_SIM_STACKSIZE_ADJUSTMENT)
#else
#  define TASK_HEAPSIZE 16384
#endif

#define FIFO_PATH     "/dev/task_heap"
#define FILL          0x5a

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* A task with its own heap makes a FIFO, which stays when the task ends */

static int task_heap_main(int argc, FAR char *argv[])
{
  struct mallinfo info = mallinfo();

  if (info.arena > TASK_HEAPSIZE)
    {
      printf("task_heap: ERROR the task has no heap of its own\n");
      return EXIT_FAILURE;
    }

  return mkfifo(FIFO_PATH, 0666) < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void task_heap_test(void)
{
  static const char data[] = "data in the fifo";
  posix_spawnattr_t attr;
  FAR char *block[4];
  char buf[sizeof(data)];
  int errors = 0;
  int pid;
  int ret;
  int fd;
  int i;
  int j;

  posix_spawnattr_init(&attr);
  posix_spawnattr_setheapsize(&attr, TASK_HEAPSIZE);
  posix_spawnattr_setstacksize(&attr, STACKSIZE);
  pid = task_spawn("task_heap", task_heap_main, NULL, &attr, NULL, NULL);
  posix_spawnattr_destroy(&attr);
  if (pid < 0)
    {
      printf("task_heap: ERROR task_spawn() failed: %d\n", pid);
      ASSERT(false);
      return;
    }

  /* Wait until the task ended and its heap is free */

  waitpid(pid, NULL, 0);
  usleep(100 * 1000);

  /* These blocks use the memory again that was the heap of the task */

  for (i = 0; i < nitems(block); i++)
    {
      block[i] = malloc(TASK_HEAPSIZE / 2);
      ASSERT(block[i] != NULL);
      memset(block[i], FILL, TASK_HEAPSIZE / 2);
    }

  fd = open(FIFO_PATH, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0)
    {
      printf("task_heap: ERROR open(%s) failed: %d\n", FIFO_PATH, errno);
      ASSERT(false);
    }

  ret = write(fd, data, sizeof(data));
  ASSERT(ret == sizeof(data));
  ret = read(fd, buf, sizeof(buf));
  ASSERT(ret == sizeof(data) && memcmp(buf, data, sizeof(data)) == 0);

  close(fd);
  unlink(FIFO_PATH);

  for (i = 0; i < nitems(block); i++)
    {
      for (j = 0; j < TASK_HEAPSIZE / 2; j++)
        {
          errors += block[i][j] != FILL;
        }

      free(block[i]);
    }

  if (errors > 0)
    {
      printf("task_heap: ERROR the FIFO changed %d bytes of other memory\n",
             errors);
      ASSERT(false);
    }

  printf("task_heap: PASS\n");
}
