/****************************************************************************
 * apps/testing/mm/shmatsync/shmatsync_main.c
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

/* msync() of an attached SysV segment returns 0.  The mapping that
 * shmat() adds has no msync() method.  The rounds call different system
 * calls before shmat(), so that the kernel stack under shmat() holds
 * different old data each time.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ROUNDS 32

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void other_syscall(int round)
{
  struct stat st;
  char buf[64];
  int fd;

  switch (round % 4)
    {
      case 0:
        stat("/", &st);
        break;

      case 1:
        fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (fd >= 0)
          {
            read(fd, buf, sizeof(buf));
            close(fd);
          }
        break;

      case 2:
        getcwd(buf, sizeof(buf));
        break;

      default:
        usleep(1000);
        break;
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  long size = 2 * sysconf(_SC_PAGESIZE);
  FAR char *p;
  int round;
  int id;

  id = shmget(IPC_PRIVATE, size, IPC_CREAT | 0600);
  if (id < 0)
    {
      printf("shmatsync: FAIL shmget: %d\n", errno);
      return EXIT_FAILURE;
    }

  for (round = 0; round < ROUNDS; round++)
    {
      other_syscall(round);

      p = shmat(id, NULL, 0);
      if (p == (FAR void *)-1)
        {
          printf("shmatsync: FAIL round %d shmat: %d\n", round, errno);
          break;
        }

      memset(p, round, size);
      if (msync(p, size, MS_SYNC) != 0)
        {
          printf("shmatsync: FAIL round %d msync: %d\n", round, errno);
          shmdt(p);
          break;
        }

      if (shmdt(p) != 0)
        {
          printf("shmatsync: FAIL round %d shmdt: %d\n", round, errno);
          break;
        }
    }

  shmctl(id, IPC_RMID, NULL);
  if (round < ROUNDS)
    {
      return EXIT_FAILURE;
    }

  printf("shmatsync: PASS (%d rounds)\n", round);
  return EXIT_SUCCESS;
}
