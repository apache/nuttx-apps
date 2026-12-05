/****************************************************************************
 * apps/testing/mm/shmend/shmend_main.c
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

/* Shared memory of a process that ends without shmdt() or munmap() is
 * released.  A fork() child attaches a SysV segment and exits: shm_nattch
 * must then be 0, and IPC_RMID frees the segment.  A fork() child maps a
 * tmpfs file (MAP_SHARED) and exits: tmpfs keeps the buffer of a mapped
 * file in place, so the file can then grow past it only when the mapping
 * is released.  The test does this several times.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/statfs.h>
#include <sys/wait.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ROUNDS    8
#define MAPSIZE   4096
#define GROWSIZE  (64 * 1024)

#ifdef CONFIG_MM_SHM
#  define SHM_CASE  " SysV"
#else
#  define SHM_CASE  ""
#endif

#ifdef CONFIG_FS_TMPFS
#  define TMPFS_CASE " tmpfs"
#else
#  define TMPFS_CASE ""
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int status_of(pid_t pid)
{
  int status;

  if (pid < 0 || waitpid(pid, &status, 0) != pid)
    {
      return -1;
    }

  return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}

#ifdef CONFIG_MM_SHM
static int shm_round(int round)
{
  struct shmid_ds ds;
  pid_t pid;
  int id;
  int rc;

  id = shmget(IPC_PRIVATE, sysconf(_SC_PAGESIZE), IPC_CREAT | 0600);
  if (id < 0)
    {
      printf("shmend: FAIL round %d shmget: %d\n", round, errno);
      return 1;
    }

  fflush(stdout);
  pid = fork();
  if (pid == 0)
    {
      FAR volatile char *p = shmat(id, NULL, 0);

      if (p == (FAR void *)-1)
        {
          _exit(3);
        }

      /* Exit with the segment attached */

      p[0] = 'C';
      _exit(0);
    }

  rc = status_of(pid);
  if (rc != 0 || shmctl(id, IPC_STAT, &ds) != 0)
    {
      printf("shmend: FAIL round %d child status %d: %d\n", round, rc,
             errno);
      shmctl(id, IPC_RMID, NULL);
      return 1;
    }

  shmctl(id, IPC_RMID, NULL);
  if (ds.shm_nattch != 0)
    {
      printf("shmend: FAIL round %d shm_nattch %lu after the end of the "
             "child\n", round, (unsigned long)ds.shm_nattch);
      return 1;
    }

  return 0;
}
#endif

#ifdef CONFIG_FS_TMPFS
static int tmpfs_round(int round)
{
  struct statfs sfs;
  char path[64];
  pid_t pid;
  int ret = 1;
  int fd;
  int rc;

  snprintf(path, sizeof(path), "%s/shmend%d", CONFIG_LIBC_TMPDIR, round);
  fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0)
    {
      printf("shmend: FAIL tmpfs round %d open %s: %d\n", round, path,
             errno);
      return 1;
    }

  if (fstatfs(fd, &sfs) != 0 || sfs.f_type != TMPFS_MAGIC)
    {
      printf("shmend: FAIL tmpfs round %d: %s is not on tmpfs\n", round,
             CONFIG_LIBC_TMPDIR);
      goto out;
    }

  if (ftruncate(fd, MAPSIZE) != 0)
    {
      printf("shmend: FAIL tmpfs round %d ftruncate: %d\n", round, errno);
      goto out;
    }

  fflush(stdout);
  pid = fork();
  if (pid == 0)
    {
      /* Exit with the file mapped */

      if (mmap(NULL, MAPSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) ==
          MAP_FAILED)
        {
          _exit(3);
        }

      _exit(0);
    }

  rc = status_of(pid);
  if (rc != 0)
    {
      printf("shmend: FAIL tmpfs round %d child status %d\n", round, rc);
      goto out;
    }

  /* tmpfs refuses this while a mapping of the file is left */

  if (ftruncate(fd, GROWSIZE) != 0)
    {
      printf("shmend: FAIL tmpfs round %d ftruncate after the end of the "
             "child: %d\n", round, errno);
      goto out;
    }

  ret = 0;

out:
  close(fd);
  unlink(path);
  return ret;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int round;

  for (round = 0; round < ROUNDS; round++)
    {
#ifdef CONFIG_MM_SHM
      if (shm_round(round) != 0)
        {
          return EXIT_FAILURE;
        }
#endif

#ifdef CONFIG_FS_TMPFS
      if (tmpfs_round(round) != 0)
        {
          return EXIT_FAILURE;
        }
#endif
    }

  printf("shmend: PASS (%d rounds:" SHM_CASE TMPFS_CASE ")\n", round);
  return EXIT_SUCCESS;
}
