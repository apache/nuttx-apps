/****************************************************************************
 * apps/testing/mm/forkprot/forkprot_main.c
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

/* A page that mprotect() made read-only stays read-only in a fork() child.
 * The parent makes a page of its heap PROT_READ and forks; the store of
 * the child to the page must end the child.  A first child checks that
 * mprotect() protects a page on this target at all (it does nothing on
 * some architectures); if not, the test is skipped.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Fork a child that stores to the page and exits with 0; with protect,
 * the child makes its copy of the page read-only first.  Return its exit
 * status, 128 if a signal ended it, or -1 on an error.
 */

static int store_in_child(FAR volatile char *page, long pgsize,
                          bool protect)
{
  pid_t pid;
  int status;

  fflush(stdout);
  pid = fork();
  if (pid < 0)
    {
      return -1;
    }

  if (pid == 0)
    {
      if (protect && mprotect((FAR void *)page, pgsize, PROT_READ) != 0)
        {
          _exit(2);
        }

      page[0] = 1;
      _exit(0);
    }

  if (waitpid(pid, &status, 0) != pid)
    {
      return -1;
    }

  return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  long pgsize = sysconf(_SC_PAGESIZE);
  FAR void *mem;
  int ret = EXIT_FAILURE;
  int rc;

  if (pgsize <= 0 || posix_memalign(&mem, pgsize, pgsize) != 0)
    {
      printf("forkprot: FAIL no page\n");
      return EXIT_FAILURE;
    }

  memset(mem, 0x5a, pgsize);

  /* Does mprotect() protect a page on this target at all? */

  if (store_in_child(mem, pgsize, true) == 0)
    {
      printf("forkprot: SKIP mprotect() does not protect pages here\n");
      ret = EXIT_SUCCESS;
      goto out;
    }

  if (mprotect(mem, pgsize, PROT_READ) != 0)
    {
      printf("forkprot: FAIL mprotect: %d\n", errno);
      goto out;
    }

  /* The child gets a copy of the page: its store must fault */

  rc = store_in_child(mem, pgsize, false);
  if (rc < 0)
    {
      printf("forkprot: FAIL fork or waitpid: %d\n", errno);
    }
  else if (rc == 0)
    {
      printf("forkprot: FAIL the child wrote to a read-only page\n");
    }
  else
    {
      printf("forkprot: PASS (child status %d)\n", rc);
      ret = EXIT_SUCCESS;
    }

out:
  mprotect(mem, pgsize, PROT_READ | PROT_WRITE);
  free(mem);
  return ret;
}
